#include "prism/contracts/paint_content.hpp"
#include "paint_content_p.hpp"
#include "prism/contracts/display_list_validation.hpp"
#include <algorithm>
#include <atomic>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace prism::contracts {
namespace {
std::atomic<std::uint64_t> last_producer{};

std::uint64_t ReserveProducer()
{
    auto current = last_producer.load(std::memory_order_relaxed);
    for (;;) {
        if (current == std::numeric_limits<std::uint64_t>::max()) {
            throw std::overflow_error("Paint producer namespace exhausted");
        }
        if (last_producer.compare_exchange_weak(current, current + 1, std::memory_order_relaxed)) {
            return current + 1;
        }
    }
}

bool ResourceLess(ResourceId lhs, ResourceId rhs)
{
    return lhs.value < rhs.value;
}

void Canonicalize(std::vector<ResourceId> &resources)
{
    std::sort(resources.begin(), resources.end(), ResourceLess);
    resources.erase(std::unique(resources.begin(), resources.end()), resources.end());
}

void CollectResources(PaintContent &content, const PaintCommandView &view)
{
    for (const auto *command : view.Commands()) {
        if (const auto *image = std::get_if<DrawImage>(command)) {
            content.images.push_back(image->image);
        } else if (const auto *glyphs = std::get_if<DrawGlyphRun>(command)) {
            content.fonts.push_back(glyphs->font);
        }
    }
    Canonicalize(content.images);
    Canonicalize(content.fonts);
}
} // namespace

struct PaintContentPool::Impl {
    const std::uint64_t producer{ReserveProducer()};
    std::uint64_t last_value{};
    std::unordered_map<std::uint64_t, std::shared_ptr<const PaintContent>> contents;

    auto Find(PaintContentId id)
    {
        if (id.producer != producer || !id.value) {
            throw std::invalid_argument("Paint content identity does not belong to this producer");
        }
        const auto found = contents.find(id.value);
        if (found == contents.end()) {
            throw std::invalid_argument("Paint content identity is unreserved or retired");
        }
        return found;
    }
};

const PaintCommandView *PaintContent::PreparedView() const noexcept
{
    return prepared_owner_ == this ? prepared_.get() : nullptr;
}

bool PaintInstance::operator==(const PaintInstance &other) const noexcept
{
    if (scopes != other.scopes) {
        return false;
    }
    if (!content || !other.content) {
        return content == other.content;
    }
    return content->id == other.content->id && content->revision == other.content->revision;
}

PaintContentPool::PaintContentPool() : impl_(std::make_unique<Impl>())
{
}

PaintContentPool::~PaintContentPool() = default;

PaintContentId PaintContentPool::Reserve()
{
    if (impl_->last_value == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Paint content identity sequence exhausted");
    }

    const auto value = ++impl_->last_value;
    impl_->contents.emplace(value, nullptr);
    return {impl_->producer, value};
}

std::shared_ptr<const PaintContent> PaintContentPool::Publish(PaintContentId id,
                                                              std::vector<DrawCommand> commands,
                                                              std::optional<LogicalRect> local_ink)
{
    const auto entry = impl_->Find(id);
    const auto &old = entry->second;
    if (old && old->commands == commands && old->local_ink == local_ink) {
        return old;
    }

    if (local_ink && !paint_detail::ValidInk(*local_ink)) {
        throw std::invalid_argument("Paint content has invalid local ink");
    }

    if (old && old->revision == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Paint content revision exhausted");
    }

    auto next = std::make_shared<PaintContent>();
    next->id = id;
    next->revision = old ? old->revision + 1 : 1;
    next->local_ink = local_ink;
    next->commands = std::move(commands);
    auto view = std::make_shared<const PaintCommandView>(next->commands);
    ValidatePaintCommands(*view);
    CollectResources(*next, *view);
    next->prepared_ = std::move(view);
    next->prepared_owner_ = next.get();

    entry->second = next;
    return next;
}

void PaintContentPool::Retire(PaintContentId id)
{
    impl_->contents.erase(impl_->Find(id));
}
} // namespace prism::contracts
