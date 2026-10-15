#include "paint_layer_cache_p.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/gpu/GrDirectContext.h"
#include "prism/contracts/display_list_validation.hpp"
#include "resource_table_p.hpp"
#include "src/core/SkCanvasPriv.h"
#include "src/gpu/ganesh/Device.h"
#include "src/gpu/ganesh/GrRenderTargetProxy.h"
#include "src/gpu/ganesh/GrResourceProvider.h"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace prism::render_skia::detail {
namespace {
void Finished(void *context)
{
    std::unique_ptr<std::shared_ptr<std::atomic<bool>>> token(
        static_cast<std::shared_ptr<std::atomic<bool>> *>(context));
    (*token)->store(true, std::memory_order_release);
}
} // namespace

PaintLayerCache::PaintLayerCache(PaintCacheOptions options) : options_(options)
{
}

bool PaintLayerCache::Enabled() const noexcept
{
    return options_.policy == PaintCachePolicy::ExactIsolation && options_.budget_bytes &&
           options_.max_entries && options_.max_side && options_.max_layer_bytes &&
           options_.builds_per_frame;
}

void PaintLayerCache::Retire(Entries::iterator entry)
{
    if (entry->retired) {
        return;
    }
    entry->retired = true;
    stats_.resident_bytes -= entry->bytes;
    stats_.retired_bytes += entry->bytes;
    ++stats_.evictions;
    entry->finished.reset();
    retired_.splice(retired_.end(), entries_, entry);
    UpdatePeak();
}

void PaintLayerCache::UpdatePeak() noexcept
{
    stats_.peak_bytes = std::max(stats_.peak_bytes, stats_.resident_bytes + stats_.retired_bytes);
    stats_.live_entries = entries_.size();
}

void PaintLayerCache::Collect(GrDirectContext &context, const Environment &environment)
{
    prepared_.clear();
    context.checkAsyncWorkCompletion();
    for (auto it = retired_.begin(); it != retired_.end();) {
        if (it->finished && it->finished->load(std::memory_order_acquire)) {
            stats_.retired_bytes -= it->bytes;
            it = retired_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = entries_.begin(); it != entries_.end();) {
        const auto &old = it->environment;
        const bool same_surface =
            old.target.surface_lifetime_id == environment.target.surface_lifetime_id;
        if (it->source.expired() || old.resources != environment.resources ||
            (same_surface && old != environment)) {
            Retire(it++);
        } else {
            ++it;
        }
    }
    // Make pressure room without releasing in-flight allocations. The retired
    // slot stays charged until Skia reports completion; admission may wait.
    if (entries_.size() + retired_.size() >= options_.max_entries && !entries_.empty()) {
        auto oldest =
            std::min_element(entries_.begin(), entries_.end(),
                             [](const Entry &a, const Entry &b) { return a.used < b.used; });
        if (frame_ - oldest->used > 1) {
            Retire(oldest);
        }
    }
    UpdatePeak();
}

bool PaintLayerCache::Room(std::size_t bytes) const noexcept
{
    const auto occupied = stats_.resident_bytes + stats_.retired_bytes;
    return bytes <= options_.max_layer_bytes && occupied <= options_.budget_bytes &&
           bytes <= options_.budget_bytes - occupied &&
           entries_.size() + retired_.size() < options_.max_entries;
}

PaintLayerCache::Entries::iterator PaintLayerCache::Find(const PaintLayerCandidate &candidate,
                                                         const Environment &environment)
{
    const auto &source = candidate.instance->content;
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->id != source->id || it->environment != environment) {
            ++it;
        } else if (it->revision != source->revision) {
            Retire(it++);
        } else if (it->suffix == candidate.suffix && it->bounds == candidate.bounds) {
            return it;
        } else {
            ++it;
        }
    }
    return entries_.end();
}

PaintLayerCache::Entries::iterator PaintLayerCache::Reserve(const PaintLayerCandidate &candidate,
                                                            const Environment &environment)
{
    const auto width = candidate.bounds.width();
    const auto height = candidate.bounds.height();
    if (width <= 0 || height <= 0) {
        ++stats_.budget_bypasses;
        return entries_.end();
    }
    // Use the same pinned sizing rule as the existing native isolation device.
    const auto backing = GrResourceProvider::MakeApprox({width, height});
    const auto color_bytes = static_cast<std::uint64_t>(backing.width()) * backing.height() * 4;
    constexpr std::size_t probe_bytes = 16u * 16u * 8u;
    if (color_bytes > (std::numeric_limits<std::size_t>::max() - probe_bytes) / 2) {
        ++stats_.budget_bypasses;
        return entries_.end();
    }
    const auto bytes = static_cast<std::size_t>(color_bytes * 2 + probe_bytes);
    if (static_cast<std::size_t>(backing.width()) > options_.max_side ||
        static_cast<std::size_t>(backing.height()) > options_.max_side || !Room(bytes)) {
        ++stats_.budget_bypasses;
        return entries_.end();
    }

    entries_.emplace_back();
    auto slot = std::prev(entries_.end());
    slot->bytes = bytes;
    slot->used = frame_;
    stats_.resident_bytes += bytes;
    UpdatePeak();
    try {
        slot->environment = environment;
        slot->id = candidate.instance->content->id;
        slot->revision = candidate.instance->content->revision;
        slot->source = candidate.instance->content;
        slot->suffix = candidate.suffix;
        slot->bounds = candidate.bounds;
        slot->backing = backing;
        return slot;
    } catch (...) {
        ++stats_.build_failures;
        Retire(slot);
        return entries_.end();
    }
}

void PaintLayerCache::Capture(Prepared &prepared, SkCanvas &canvas)
{
    auto entry = prepared.entry;
    try {
        auto *device = SkCanvasPriv::TopDevice(&canvas);
        const auto &bounds = prepared.candidate.bounds;
        if (!device || device->isNoPixelsDevice() || device->width() != bounds.width() ||
            device->height() != bounds.height() ||
            device->localToDevice() != SkMatrix::Translate(-bounds.x(), -bounds.y())) {
            throw std::runtime_error("Native isolation raster environment differs");
        }
        // This owner is used only by Ganesh GLES surfaces. A failed Ganesh
        // createDevice produces NoPixelsDevice, rejected above. Never copy a
        // non-texture native target in order to populate the cache.
        auto *proxy = static_cast<skgpu::ganesh::Device *>(device)->targetProxy();
        if (!proxy || !proxy->asTextureProxy()) {
            throw std::runtime_error("Native isolation is not already texture backed");
        }
        if (proxy->backingStoreDimensions() != entry->backing || proxy->numSamples() != 1 ||
            device->imageInfo().colorType() != kRGBA_8888_SkColorType ||
            device->imageInfo().colorSpace()) {
            backing_contract_failed_ = true;
            ++stats_.backing_contract_failures;
            throw std::runtime_error("Native isolation exceeds reserved backing contract");
        }

        // Exactly as native restore: freeze the finished device and alias its
        // existing texture view. No second raster pass, allocation or readback.
        device->setImmutable();
        auto image = device->snapSpecial();
        if (!image || !image->isGaneshBacked() || image->dimensions() != bounds.size() ||
            image->subset() != SkIRect::MakeSize(bounds.size())) {
            throw std::runtime_error("Native isolation snapshot unavailable");
        }
        entry->image = std::move(image);
        ++stats_.builds;
    } catch (...) {
        ++stats_.build_failures;
        Retire(entry);
        if (backing_contract_failed_) {
            prepared_.clear();
        }
    }
}

void PaintLayerCache::CancelPending() noexcept
{
    for (const auto &[index, prepared] : pending_) {
        Retire(prepared.entry);
        ++stats_.build_failures;
    }
    pending_.clear();
}

void PaintLayerCache::Prepare(const contracts::DisplayList &list, const ResourceTable &resources,
                              GrDirectContext &context, contracts::GpuTargetIdentity target,
                              int width, int height, int samples,
                              const contracts::DamageRegion &repair)
{
    if (!Enabled()) {
        return;
    }
    // A raw caller may catch a replay exception and reuse the renderer before
    // Finish was reached. Pending indices belong only to their original frame.
    CancelPending();
    try {
        if (frame_ == std::numeric_limits<std::uint64_t>::max()) {
            prepared_.clear();
            ++stats_.policy_bypasses;
            return;
        }
        ++frame_;
        const Environment environment{target, width, height, resources.ResourceEpoch()};
        Collect(context, environment);
        if (samples != 0 || backing_contract_failed_) {
            ++stats_.policy_bypasses;
            return;
        }
        contracts::ValidateDisplayList(list);
        const contracts::PaintCommandView view(list);
        // Never let cached pixels hide a missing font or image registration.
        for (const auto *command : view.Commands()) {
            if (const auto *glyphs = std::get_if<contracts::DrawGlyphRun>(command);
                glyphs && !resources.HasFont(glyphs->font)) {
                return;
            }
            if (const auto *image = std::get_if<contracts::DrawImage>(command);
                image && !resources.HasImage(image->image)) {
                return;
            }
        }
        auto candidates = PlanPaintLayers(view, resources, width, height, repair, options_, stats_);
        std::size_t fills{};
        for (auto &candidate : candidates) {
            auto entry = Find(candidate, environment);
            if (entry == entries_.end()) {
                ++stats_.misses;
                if (fills >= options_.builds_per_frame) {
                    ++stats_.budget_bypasses;
                    continue;
                }
                ++fills;
                entry = Reserve(candidate, environment);
                if (entry == entries_.end()) {
                    if (backing_contract_failed_) {
                        prepared_.clear();
                        break;
                    }
                    continue;
                }
            }
            if (entry->image || entry->used == frame_) {
                const auto first = candidate.first;
                if (entry->image ||
                    std::any_of(pending_.begin(), pending_.end(),
                                [entry](const auto &item) { return item.second.entry == entry; })) {
                    prepared_.emplace(first, Prepared{entry, std::move(candidate)});
                } else {
                    const auto last = candidate.last;
                    pending_.emplace(last, Prepared{entry, std::move(candidate)});
                }
            }
        }
        UpdatePeak();
    } catch (...) {
        // Admission is optional. No destination pixels have been cleared yet.
        prepared_.clear();
        pending_.clear();
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (!it->image) {
                Retire(it++);
            } else {
                ++it;
            }
        }
        ++stats_.build_failures;
    }
}

std::optional<PaintLayerReplay> PaintLayerCache::Draw(std::size_t index, SkCanvas &canvas)
{
    if (auto pending = pending_.find(index); pending != pending_.end()) {
        if (!backing_contract_failed_) {
            Capture(pending->second, canvas);
        } else {
            Retire(pending->second.entry);
        }
        pending_.erase(pending);
        return {};
    }
    const auto layer = prepared_.find(index);
    if (layer == prepared_.end() || !layer->second.entry->image) {
        return {};
    }
    const auto &prepared = layer->second;
    const auto &candidate = prepared.candidate;
    const auto device_bounds = canvas.getTotalMatrix().mapRect(SkRect::Make(candidate.bounds));
    SkPaint paint;
    paint.setAlphaf(candidate.opacity);
    paint.setAntiAlias(true);
    // Same path as native PopOpacity: drawSpecial uses the retained logical
    // subset and native backing, with a device-to-device integer transform.
    SkCanvasPriv::TopDevice(&canvas)->drawSpecial(
        prepared.entry->image.get(), SkMatrix::Translate(device_bounds.x(), device_bounds.y()),
        SkSamplingOptions(), paint);
    prepared.entry->used = frame_;
    ++stats_.hits;
    stats_.reused_draws += candidate.draws;
    stats_.reused_glyphs += candidate.glyphs;
    return PaintLayerReplay{candidate.last, candidate.opacity_count};
}

void PaintLayerCache::Finish(GrDirectContext &context) noexcept
{
    try {
        CancelPending();
        prepared_.clear();
        if (std::none_of(retired_.begin(), retired_.end(),
                         [](const Entry &entry) { return !entry.finished; })) {
            return;
        }
        // Named completion owns a separate shared token, never the cache object.
        // Abandon/context teardown can call it after this owner has been cleared.
        auto token = std::make_shared<std::atomic<bool>>(false);
        auto callback = std::make_unique<std::shared_ptr<std::atomic<bool>>>(token);
        for (auto &entry : retired_) {
            if (!entry.finished) {
                entry.finished = token;
            }
        }
        GrFlushInfo info;
        info.fFinishedProc = Finished;
        info.fFinishedContext = callback.release();
        context.flush(info);
        context.submit(GrSyncCpu::kNo);
    } catch (...) {
        // Retain pending charges and retry completion registration next frame.
        ++stats_.build_failures;
    }
}

void PaintLayerCache::ReleaseTarget(contracts::GpuTargetIdentity target)
{
    CancelPending();
    prepared_.clear();
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->environment.target == target) {
            Retire(it++);
        } else {
            ++it;
        }
    }
    UpdatePeak();
}

void PaintLayerCache::Clear() noexcept
{
    pending_.clear();
    prepared_.clear();
    entries_.clear();
    retired_.clear();
    stats_.resident_bytes = 0;
    stats_.retired_bytes = 0;
    stats_.live_entries = 0;
}

PaintCacheStats PaintLayerCache::Stats() const noexcept
{
    return stats_;
}
} // namespace prism::render_skia::detail
