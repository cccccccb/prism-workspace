#include "prism/contracts/paint_content.hpp"
#include "paint_content_p.hpp"
#include "prism/contracts/display_list_validation.hpp"
#include <algorithm>
#include <atomic>
#include <limits>
#include <set>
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

struct PaintPublicationWork::Impl {
    enum class Phase { Compare, Expand, Validate, Resources, Images, Fonts, Commit, Done };
    PaintContentPool &pool;
    std::shared_ptr<const PaintContent> old, result;
    std::shared_ptr<PaintContent> next;
    std::unique_ptr<PaintExpansionWork> expansion;
    std::shared_ptr<PaintCommandView> view;
    std::unique_ptr<PaintValidationWork> numeric;
    std::set<std::uint64_t> images, fonts;
    Phase phase{Phase::Compare};
    std::size_t cursor{}, completed{};
    bool failed{}, expanded_resources{};
    std::size_t dependency_cursor{};

    Impl(PaintContentPool &owner) : pool(owner)
    {
    }
};

PaintPublicationWork::PaintPublicationWork(PaintContentPool &pool, PaintContentId id,
                                           std::vector<DrawCommand> commands,
                                           std::optional<LogicalRect> ink)
    : impl_(std::make_unique<Impl>(pool))
{
    auto &work = *impl_;
    work.old = pool.impl_->Find(id)->second;
    work.next = std::make_shared<PaintContent>();
    work.next->id = id;
    work.next->local_ink = ink;
    work.next->commands = std::move(commands);
    if (ink && !paint_detail::ValidInk(*ink)) {
        throw std::invalid_argument("Paint content has invalid local ink");
    }
    if (!work.old || work.old->local_ink != ink ||
        work.old->commands.size() != work.next->commands.size()) {
        work.phase = Impl::Phase::Expand;
    }
}

PaintPublicationWork::~PaintPublicationWork() = default;

bool PaintPublicationWork::Ready() const noexcept
{
    return !impl_->failed && impl_->phase == Impl::Phase::Done;
}

std::size_t PaintPublicationWork::CompletedWork() const noexcept
{
    return impl_->completed;
}

std::shared_ptr<const PaintContent> PaintPublicationWork::Result() const
{
    if (!Ready()) {
        throw std::logic_error("Paint publication is not ready");
    }
    return impl_->result;
}

bool PaintPublicationWork::Advance(std::size_t budget,
                                   std::chrono::steady_clock::time_point deadline)
{
    auto &work = *impl_;
    using Phase = Impl::Phase;
    if (work.failed) {
        throw std::logic_error("Failed paint publication cannot resume");
    }
    try {
        while (!Ready() && budget && std::chrono::steady_clock::now() < deadline) {
            switch (work.phase) {
            case Phase::Compare:
                if (work.cursor < work.next->commands.size()) {
                    const auto index = work.cursor++;
                    if (work.old->commands[index] != work.next->commands[index]) {
                        work.phase = Phase::Expand;
                    }
                } else {
                    if (work.pool.impl_->Find(work.next->id)->second != work.old) {
                        throw std::logic_error("Paint publication source changed");
                    }
                    work.result = work.old;
                    work.phase = Phase::Done;
                }
                break;
            case Phase::Expand:
                if (!work.expansion) {
                    if (work.old &&
                        work.old->revision == std::numeric_limits<std::uint64_t>::max()) {
                        throw std::overflow_error("Paint content revision exhausted");
                    }
                    work.next->revision = work.old ? work.old->revision + 1 : 1;
                    work.expansion = std::make_unique<PaintExpansionWork>(work.next->commands);
                } else {
                    const auto before = work.expansion->CompletedWork();
                    const auto ready = work.expansion->Advance(budget, deadline);
                    const auto used = work.expansion->CompletedWork() - before;
                    work.completed += used;
                    budget -= used;
                    if (!ready) {
                        return false;
                    }
                    work.view = std::make_shared<PaintCommandView>(work.expansion->Take());
                    work.numeric = std::make_unique<PaintValidationWork>(*work.view);
                    work.phase = Phase::Validate;
                    continue;
                }
                break;
            case Phase::Validate: {
                const auto before = work.numeric->CompletedWork();
                const auto ready = work.numeric->Advance(budget, deadline);
                const auto used = work.numeric->CompletedWork() - before;
                work.completed += used;
                budget -= used;
                if (!ready) {
                    return false;
                }
                work.cursor = 0;
                work.phase = Phase::Resources;
                continue;
            }
            case Phase::Resources: {
                const auto size = work.expanded_resources ? work.view->Commands().size()
                                                          : work.next->commands.size();
                if (work.cursor == size) {
                    work.phase = Phase::Images;
                    break;
                }
                const auto *command = work.expanded_resources ? work.view->Commands()[work.cursor]
                                                              : &work.next->commands[work.cursor];
                if (const auto *instance = std::get_if<PaintInstance>(command)) {
                    const auto &content = *instance->content;
                    if (!content.PreparedView()) {
                        // External content has no trusted dependency summary.
                        work.expanded_resources = true;
                        work.cursor = 0;
                        work.dependency_cursor = 0;
                        break;
                    }
                    if (work.dependency_cursor < content.images.size()) {
                        work.images.insert(content.images[work.dependency_cursor++].value);
                    } else {
                        const auto font = work.dependency_cursor - content.images.size();
                        if (font < content.fonts.size()) {
                            work.fonts.insert(content.fonts[font].value);
                            ++work.dependency_cursor;
                        }
                    }
                    if (work.dependency_cursor < content.images.size() + content.fonts.size()) {
                        break;
                    }
                } else if (const auto *image = std::get_if<DrawImage>(command)) {
                    work.images.insert(image->image.value);
                } else if (const auto *run = std::get_if<DrawGlyphRun>(command)) {
                    work.fonts.insert(run->font.value);
                }
                ++work.cursor;
                work.dependency_cursor = 0;
                break;
            }
            case Phase::Images:
                if (!work.images.empty()) {
                    work.next->images.push_back({*work.images.begin()});
                    work.images.erase(work.images.begin());
                } else {
                    work.phase = Phase::Fonts;
                }
                break;
            case Phase::Fonts:
                if (!work.fonts.empty()) {
                    work.next->fonts.push_back({*work.fonts.begin()});
                    work.fonts.erase(work.fonts.begin());
                } else {
                    work.phase = Phase::Commit;
                }
                break;
            case Phase::Commit: {
                auto entry = work.pool.impl_->Find(work.next->id);
                if (entry->second != work.old) {
                    throw std::logic_error("Paint publication source changed");
                }
                work.next->prepared_ = work.view;
                work.next->prepared_owner_ = work.next.get();
                entry->second = work.next;
                work.result = work.next;
                work.phase = Phase::Done;
                break;
            }
            case Phase::Done:
                break;
            }
            --budget;
            ++work.completed;
        }
    } catch (...) {
        work.failed = true;
        throw;
    }
    return Ready();
}

std::shared_ptr<const PaintContent> PaintContentPool::Publish(PaintContentId id,
                                                              std::vector<DrawCommand> commands,
                                                              std::optional<LogicalRect> local_ink)
{
    PaintPublicationWork work(*this, id, std::move(commands), local_ink);
    while (!work.Advance(1024, std::chrono::steady_clock::time_point::max())) {
    }
    return work.Result();
}

void PaintContentPool::Retire(PaintContentId id)
{
    impl_->contents.erase(impl_->Find(id));
}
} // namespace prism::contracts
