#include "paint_content_p.hpp"
#include "prism/contracts/paint_content.hpp"
#include <algorithm>
#include <deque>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace prism::contracts {
namespace {
enum class ScopeKind { Clip, Transform, Opacity };

std::optional<ScopeKind> PushKind(const DrawCommand &command)
{
    if (std::holds_alternative<PushClipRect>(command) ||
        std::holds_alternative<PushClipRoundedRect>(command) ||
        std::holds_alternative<PushClipContour>(command)) {
        return ScopeKind::Clip;
    }
    if (std::holds_alternative<PushTransform>(command) ||
        std::holds_alternative<PushProjectiveTransform>(command)) {
        return ScopeKind::Transform;
    }
    if (std::holds_alternative<PushOpacity>(command)) {
        return ScopeKind::Opacity;
    }
    return {};
}

std::optional<ScopeKind> PopKind(const DrawCommand &command)
{
    if (std::holds_alternative<PopClip>(command)) {
        return ScopeKind::Clip;
    }
    if (std::holds_alternative<PopTransform>(command)) {
        return ScopeKind::Transform;
    }
    if (std::holds_alternative<PopOpacity>(command)) {
        return ScopeKind::Opacity;
    }
    return {};
}

struct ScopeCommand {
    template <typename T> DrawCommand operator()(const T &scope) const
    {
        return scope;
    }
};

DrawCommand CloseScope(const PaintScope &scope)
{
    if (std::holds_alternative<PushOpacity>(scope)) {
        return PopOpacity{};
    }
    if (std::holds_alternative<PushTransform>(scope) ||
        std::holds_alternative<PushProjectiveTransform>(scope)) {
        return PopTransform{};
    }
    return PopClip{};
}
} // namespace

struct PaintCommandView::Impl {
    std::deque<DrawCommand> owned;
    std::vector<const DrawCommand *> commands;
    std::vector<PaintInstanceRange> ranges;
    std::unordered_set<const PaintContent *> active;
    std::size_t instances{};
    std::size_t instance_depth_max{};
    std::size_t scope_depth_max{};

    struct Frame {
        enum class Kind { Range, Instance, Prepared };
        Kind kind{Kind::Range};
        std::span<const DrawCommand> input;
        const PaintInstance *instance{};
        const PaintCommandView *prepared{};
        std::vector<ScopeKind> scopes;
        std::size_t cursor{}, depth{}, scope_depth{}, range{}, offset{}, stage{};
    };

    std::vector<Frame> pending;
    std::size_t completed{};
    bool failed{};

    void Range(std::span<const DrawCommand> input, std::size_t depth, std::size_t scope_depth)
    {
        if (input.size() > paint_detail::CommandLimit) {
            throw std::invalid_argument("Paint local command limit is 100000");
        }
        instance_depth_max = std::max(instance_depth_max, depth);
        scope_depth_max = std::max(scope_depth_max, scope_depth);
        Frame frame;
        frame.input = input;
        frame.depth = depth;
        frame.scope_depth = scope_depth;
        pending.push_back(std::move(frame));
    }

    void Prepared(const PaintCommandView &view, std::size_t depth, std::size_t scope_depth)
    {
        if (view.InstanceDepth() + depth > paint_detail::InstanceDepthLimit ||
            view.ScopeDepth() + scope_depth > paint_detail::ScopeDepthLimit ||
            view.Instances().size() > paint_detail::CommandLimit - instances ||
            view.Commands().size() > paint_detail::CommandLimit - commands.size()) {
            throw std::invalid_argument("Composed paint content exceeds expansion budgets");
        }
        instance_depth_max = std::max(instance_depth_max, depth + view.InstanceDepth());
        scope_depth_max = std::max(scope_depth_max, scope_depth + view.ScopeDepth());
        instances += view.Instances().size();
        Frame frame;
        frame.kind = Frame::Kind::Prepared;
        frame.prepared = &view;
        frame.offset = commands.size();
        pending.push_back(std::move(frame));
    }

    void Append(const DrawCommand &command)
    {
        if (commands.size() >= paint_detail::CommandLimit) {
            throw std::invalid_argument("Paint expanded command limit is 100000");
        }
        commands.push_back(&command);
    }

    void Own(DrawCommand command)
    {
        owned.push_back(std::move(command));
        Append(owned.back());
    }

    void Instance(const PaintInstance &instance, std::size_t depth, std::size_t scope_depth)
    {
        const auto &content = instance.content;
        if (!content || !content->id.producer || !content->id.value || !content->revision) {
            throw std::invalid_argument("Paint instance has no valid immutable content identity");
        }
        if (content->local_ink && !paint_detail::ValidInk(*content->local_ink)) {
            throw std::invalid_argument("Paint content has invalid local ink");
        }
        if (depth >= paint_detail::InstanceDepthLimit) {
            throw std::invalid_argument("Paint instance depth exceeds 1024");
        }
        if (instance.scopes.size() > paint_detail::ScopeDepthLimit - scope_depth) {
            throw std::invalid_argument("Paint graphics scope depth exceeds 256");
        }
        if (++instances > paint_detail::CommandLimit) {
            throw std::invalid_argument("Paint instance occurrence limit is 100000");
        }
        if (!active.insert(content.get()).second) {
            throw std::invalid_argument("Paint content graph contains a cycle");
        }
        Frame frame;
        frame.kind = Frame::Kind::Instance;
        frame.instance = &instance;
        frame.depth = depth;
        frame.scope_depth = scope_depth;
        frame.range = ranges.size();
        ranges.push_back({&instance, commands.size(), 0, 0, 0});
        pending.push_back(std::move(frame));
    }

    void StepRange(Frame &frame)
    {
        if (frame.cursor == frame.input.size()) {
            if (!frame.scopes.empty()) {
                throw std::invalid_argument("Paint local content has an unclosed scope");
            }
            pending.pop_back();
            return;
        }
        const auto &command = frame.input[frame.cursor++];
        if (const auto *instance = std::get_if<PaintInstance>(&command)) {
            Instance(*instance, frame.depth, frame.scope_depth + frame.scopes.size());
            return;
        }
        if (const auto kind = PushKind(command)) {
            if (frame.scope_depth + frame.scopes.size() >= paint_detail::ScopeDepthLimit) {
                throw std::invalid_argument("Paint graphics scope depth exceeds 256");
            }
            frame.scopes.push_back(*kind);
            scope_depth_max = std::max(scope_depth_max, frame.scope_depth + frame.scopes.size());
        } else if (const auto kind = PopKind(command)) {
            if (frame.scopes.empty() || frame.scopes.back() != *kind) {
                throw std::invalid_argument("Paint local scope pop does not match its push");
            }
            frame.scopes.pop_back();
        }
        Append(command);
    }

    void StepInstance(Frame &frame)
    {
        const auto &instance = *frame.instance;
        if (frame.stage == 0) {
            if (frame.cursor < instance.scopes.size()) {
                Own(std::visit(ScopeCommand{}, instance.scopes[frame.cursor++]));
                return;
            }
            ranges[frame.range].content_begin = commands.size();
            frame.stage = 1;
            if (const auto *prepared = instance.content->PreparedView()) {
                Prepared(*prepared, frame.depth + 1, frame.scope_depth + instance.scopes.size());
            } else {
                Range(instance.content->commands, frame.depth + 1,
                      frame.scope_depth + instance.scopes.size());
            }
            return;
        }
        if (frame.stage == 1) {
            ranges[frame.range].content_end = commands.size();
            frame.stage = 2;
        }
        if (frame.cursor) {
            Own(CloseScope(instance.scopes[--frame.cursor]));
            return;
        }
        ranges[frame.range].end = commands.size();
        active.erase(instance.content.get());
        pending.pop_back();
    }

    void StepPrepared(Frame &frame)
    {
        const auto &view = *frame.prepared;
        if (frame.stage == 0) {
            if (frame.cursor < view.Commands().size()) {
                Append(*view.Commands()[frame.cursor++]);
                return;
            }
            frame.stage = 1;
            frame.cursor = 0;
        }
        if (frame.cursor < view.Instances().size()) {
            auto range = view.Instances()[frame.cursor++];
            range.begin += frame.offset;
            range.content_begin += frame.offset;
            range.content_end += frame.offset;
            range.end += frame.offset;
            ranges.push_back(range);
            return;
        }
        pending.pop_back();
    }

    bool Advance(std::size_t max_work, std::chrono::steady_clock::time_point deadline)
    {
        if (failed) {
            throw std::logic_error("Failed paint expansion cannot resume");
        }
        const bool timed = deadline != std::chrono::steady_clock::time_point::max();
        try {
            while (!pending.empty() && max_work &&
                   (!timed || std::chrono::steady_clock::now() < deadline)) {
                auto &frame = pending.back();
                switch (frame.kind) {
                case Frame::Kind::Range:
                    StepRange(frame);
                    break;
                case Frame::Kind::Instance:
                    StepInstance(frame);
                    break;
                case Frame::Kind::Prepared:
                    StepPrepared(frame);
                    break;
                }
                ++completed;
                --max_work;
            }
        } catch (...) {
            failed = true;
            throw;
        }
        if (pending.empty()) {
            // Published views retain output only, not a depth-sized traversal stack.
            std::vector<Frame>().swap(pending);
            return true;
        }
        return false;
    }
};

PaintCommandView::PaintCommandView() : impl_(std::make_unique<Impl>())
{
}

PaintCommandView::PaintCommandView(std::span<const DrawCommand> commands) : PaintCommandView()
{
    impl_->Range(commands, 0, 0);
    while (
        !impl_->Advance(paint_detail::CommandLimit, std::chrono::steady_clock::time_point::max())) {
    }
}

PaintExpansionWork::PaintExpansionWork(std::span<const DrawCommand> commands)
{
    view_.impl_->Range(commands, 0, 0);
}

bool PaintExpansionWork::Advance(std::size_t max_work,
                                 std::chrono::steady_clock::time_point deadline)
{
    if (!view_.impl_) {
        throw std::logic_error("Paint expansion result already consumed");
    }
    return view_.impl_->Advance(max_work, deadline);
}

bool PaintExpansionWork::Ready() const noexcept
{
    return view_.impl_ && !view_.impl_->failed && view_.impl_->pending.empty();
}

std::size_t PaintExpansionWork::CompletedWork() const noexcept
{
    return view_.impl_ ? view_.impl_->completed : 0;
}

PaintCommandView PaintExpansionWork::Take()
{
    if (!Ready()) {
        throw std::logic_error("Paint expansion result is unavailable");
    }
    return std::move(view_);
}

PaintCommandView::PaintCommandView(const DisplayList &list) : PaintCommandView(list.commands)
{
}

PaintCommandView::~PaintCommandView() = default;

PaintCommandView::PaintCommandView(PaintCommandView &&) noexcept = default;

PaintCommandView &PaintCommandView::operator=(PaintCommandView &&) noexcept = default;

std::span<const DrawCommand *const> PaintCommandView::Commands() const noexcept
{
    return impl_ ? std::span<const DrawCommand *const>(impl_->commands)
                 : std::span<const DrawCommand *const>{};
}

std::span<const PaintInstanceRange> PaintCommandView::Instances() const noexcept
{
    return impl_ ? std::span<const PaintInstanceRange>(impl_->ranges)
                 : std::span<const PaintInstanceRange>{};
}

std::size_t PaintCommandView::InstanceDepth() const noexcept
{
    return impl_ ? impl_->instance_depth_max : 0;
}

std::size_t PaintCommandView::ScopeDepth() const noexcept
{
    return impl_ ? impl_->scope_depth_max : 0;
}

bool SamePaintCommands(std::span<const DrawCommand> lhs, std::span<const DrawCommand> rhs)
{
    if (lhs.size() == 1 && rhs.size() == 1) {
        const auto *a = std::get_if<PaintInstance>(&lhs.front());
        const auto *b = std::get_if<PaintInstance>(&rhs.front());
        if (a && b && a->content && a->content == b->content && a->scopes == b->scopes) {
            const auto *view = a->content->PreparedView();
            if (view && view->InstanceDepth() < paint_detail::InstanceDepthLimit &&
                view->Instances().size() < paint_detail::CommandLimit &&
                a->scopes.size() <= paint_detail::ScopeDepthLimit - view->ScopeDepth() &&
                a->scopes.size() * 2 <= paint_detail::CommandLimit - view->Commands().size()) {
                return true;
            }
        }
    }
    const PaintCommandView left(lhs);
    const PaintCommandView right(rhs);
    const auto a = left.Commands();
    const auto b = right.Commands();
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t index = 0; index < a.size(); ++index) {
        if (*a[index] != *b[index]) {
            return false;
        }
    }
    return true;
}
} // namespace prism::contracts
