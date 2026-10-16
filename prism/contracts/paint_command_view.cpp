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

    void Prepared(const PaintCommandView &view, std::size_t instance_depth, std::size_t scope_depth)
    {
        if (view.InstanceDepth() + instance_depth > paint_detail::InstanceDepthLimit ||
            view.ScopeDepth() + scope_depth > paint_detail::ScopeDepthLimit ||
            view.Instances().size() > paint_detail::CommandLimit - instances ||
            view.Commands().size() > paint_detail::CommandLimit - commands.size()) {
            throw std::invalid_argument("Composed paint content exceeds expansion budgets");
        }

        instance_depth_max = std::max(instance_depth_max, instance_depth + view.InstanceDepth());
        scope_depth_max = std::max(scope_depth_max, scope_depth + view.ScopeDepth());
        instances += view.Instances().size();
        const auto offset = commands.size();
        commands.insert(commands.end(), view.Commands().begin(), view.Commands().end());
        for (auto range : view.Instances()) {
            range.begin += offset;
            range.content_begin += offset;
            range.content_end += offset;
            range.end += offset;
            ranges.push_back(range);
        }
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

    void Instance(const PaintInstance &instance, std::size_t instance_depth,
                  std::size_t scope_depth)
    {
        const auto &content = instance.content;
        if (!content || !content->id.producer || !content->id.value || !content->revision) {
            throw std::invalid_argument("Paint instance has no valid immutable content identity");
        }
        if (content->local_ink && !paint_detail::ValidInk(*content->local_ink)) {
            throw std::invalid_argument("Paint content has invalid local ink");
        }
        if (instance_depth >= paint_detail::InstanceDepthLimit) {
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

        const auto index = ranges.size();
        ranges.push_back({&instance, commands.size(), 0, 0, 0});
        for (const auto &scope : instance.scopes) {
            Own(std::visit(ScopeCommand{}, scope));
        }
        ranges[index].content_begin = commands.size();
        if (const auto *prepared = content->PreparedView()) {
            Prepared(*prepared, instance_depth + 1, scope_depth + instance.scopes.size());
        } else {
            Range(content->commands, instance_depth + 1, scope_depth + instance.scopes.size());
        }
        ranges[index].content_end = commands.size();
        for (auto scope = instance.scopes.rbegin(); scope != instance.scopes.rend(); ++scope) {
            Own(CloseScope(*scope));
        }
        ranges[index].end = commands.size();

        active.erase(content.get());
    }

    void Range(std::span<const DrawCommand> input, std::size_t instance_depth,
               std::size_t scope_depth)
    {
        if (input.size() > paint_detail::CommandLimit) {
            throw std::invalid_argument("Paint local command limit is 100000");
        }
        instance_depth_max = std::max(instance_depth_max, instance_depth);
        scope_depth_max = std::max(scope_depth_max, scope_depth);
        std::vector<ScopeKind> scopes;
        for (const auto &command : input) {
            if (const auto *instance = std::get_if<PaintInstance>(&command)) {
                Instance(*instance, instance_depth, scope_depth + scopes.size());
                continue;
            }
            if (const auto kind = PushKind(command)) {
                if (scope_depth + scopes.size() >= paint_detail::ScopeDepthLimit) {
                    throw std::invalid_argument("Paint graphics scope depth exceeds 256");
                }
                scopes.push_back(*kind);
                scope_depth_max = std::max(scope_depth_max, scope_depth + scopes.size());
            } else if (const auto kind = PopKind(command)) {
                if (scopes.empty() || scopes.back() != *kind) {
                    throw std::invalid_argument("Paint local scope pop does not match its push");
                }
                scopes.pop_back();
            }
            Append(command);
        }
        if (!scopes.empty()) {
            throw std::invalid_argument("Paint local content has an unclosed scope");
        }
    }
};

PaintCommandView::PaintCommandView(std::span<const DrawCommand> commands)
    : impl_(std::make_unique<Impl>())
{
    impl_->Range(commands, 0, 0);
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
