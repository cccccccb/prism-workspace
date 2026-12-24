#include "prism/runtime/display_list_builder.hpp"

#include "paint_builder_state_p.hpp"

#include "prism/contracts/display_list_validation.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <type_traits>
#include <variant>

namespace prism::runtime {
namespace {
struct SubtreeOpacity {
    contracts::NodeId root;
    double value;
};

void EmitShadow(const RenderNode &node, const ShadowVisual &shadow, contracts::DisplayList &list)
{
    if (node.contour) {
        list.commands.emplace_back(contracts::ContourShadow{
            *node.contour, shadow.blur, shadow.offset_y, shadow.color, shadow.inset,
            shadow.offset_x, shadow.spread, shadow.style, shadow.gradient});
    } else {
        list.commands.emplace_back(contracts::RoundedRectShadow{
            node.bounds, shadow.radius, shadow.blur, shadow.offset_y, shadow.color, shadow.inset,
            shadow.offset_x, shadow.spread, shadow.style, shadow.gradient});
    }
}

void EmitClip(const RenderNode &node, contracts::DisplayList &list)
{
    if (node.contour) {
        list.commands.emplace_back(contracts::PushClipContour{*node.contour});
    } else if (node.clip_radius > 0) {
        list.commands.emplace_back(contracts::PushClipRoundedRect{node.bounds, node.clip_radius});
    } else {
        list.commands.emplace_back(contracts::PushClipRect{node.bounds});
    }
}

contracts::LogicalRect ResolvePrimitiveRect(const RenderNode &node,
                                            const std::optional<contracts::LogicalRect> &local)
{
    if (!local) {
        return node.bounds;
    }
    return {node.bounds.x + local->x, node.bounds.y + local->y, local->width, local->height};
}

void EmitFill(const RenderNode &node, const RectVisual &visual, contracts::DisplayList &list)
{
    if (node.contour && !visual.local_rect) {
        list.commands.emplace_back(
            contracts::FillContour{*node.contour, visual.color, visual.gradient});
    } else {
        list.commands.emplace_back(contracts::FillRect{
            ResolvePrimitiveRect(node, visual.local_rect), visual.color, visual.gradient});
    }
}

void EmitFill(const RenderNode &node, const RoundedRectVisual &visual, contracts::DisplayList &list)
{
    if (node.contour && !visual.local_rect) {
        list.commands.emplace_back(
            contracts::FillContour{*node.contour, visual.color, visual.gradient});
    } else {
        list.commands.emplace_back(
            contracts::FillRoundedRect{ResolvePrimitiveRect(node, visual.local_rect), visual.radius,
                                       visual.color, visual.gradient});
    }
}

void EmitBorder(const RenderNode &node, const BorderVisual &border, contracts::DisplayList &list)
{
    if (node.contour) {
        list.commands.emplace_back(
            contracts::StrokeContour{*node.contour, border.width, border.color, border.gradient});
    } else {
        list.commands.emplace_back(contracts::StrokeRoundedRect{
            node.bounds, border.radius, border.width, border.color, border.gradient});
    }
}

void PushPresentation(const RenderNode &node, contracts::DisplayList &list)
{
    if (!node.presentation_scope) {
        return;
    }
    const auto &value = node.presentation;
    list.commands.emplace_back(PaintTransform(node.bounds, value));
    // Keep scopes even at their identity values. Animation samples then
    // change values without repeatedly changing DisplayList structure.
    list.commands.emplace_back(contracts::PushOpacity{value.opacity});
}

static void PopContext(const RenderNode &node, contracts::DisplayList &list)
{
    if (node.clip) {
        list.commands.emplace_back(contracts::PopClip{});
    }

    if (node.presentation_scope) {
        list.commands.emplace_back(contracts::PopOpacity{});
        list.commands.emplace_back(contracts::PopTransform{});
    }
}

class VisualPrimitiveEmitter {
public:
    VisualPrimitiveEmitter(const RenderNode &node, contracts::ResourceId font) noexcept
        : node_(node), font_(font)
    {
    }

    void operator()(const ShadowVisual &shadow)
    {
        EmitShadow(node_, shadow, shadow.inset ? overlays_ : shadows_);
    }

    void operator()(const BorderVisual &border)
    {
        EmitBorder(node_, border, overlays_);
    }

    void operator()(const TextSelectionVisual &selection)
    {
        for (auto rect : selection.rectangles) {
            rect.x += node_.bounds.x;
            rect.y += node_.bounds.y;
            visuals_.commands.emplace_back(contracts::FillRect{rect, selection.color});
        }
    }

    void operator()(const RectVisual &rect)
    {
        EmitFill(node_, rect, visuals_);
    }

    void operator()(const RoundedRectVisual &rect)
    {
        EmitFill(node_, rect, visuals_);
    }

    void operator()(const ImageVisual &image)
    {
        visuals_.commands.emplace_back(contracts::DrawImage{image.image, node_.bounds, image.fit});
    }

    void operator()(const IconVisual &icon)
    {
        const auto size =
            std::max(0.0, std::min(node_.bounds.width, node_.bounds.height) - 2 * icon.padding);
        visuals_.commands.emplace_back(
            contracts::DrawIcon{icon.name,
                                icon.icon_theme,
                                {node_.bounds.x + (node_.bounds.width - size) / 2,
                                 node_.bounds.y + (node_.bounds.height - size) / 2, size, size},
                                icon.palette});
    }

    void operator()(const ExternalSurfaceVisual &) noexcept
    {
        // External zero-copy DMA-BUF surfaces bypass Skia rasterization and bind directly
        // to the compositor subsurface at presentation time.
    }

    void operator()(const TextVisual &text)
    {
        for (const auto &shaped_run : text.shaped.runs) {
            if (shaped_run.glyphs.empty()) {
                continue;
            }
            contracts::DrawGlyphRun run;
            run.font = shaped_run.font ? shaped_run.font : font_;
            run.color = text.color;
            run.font_size = text.font_size;
            run.glyphs = shaped_run.glyphs;
            for (auto &glyph : run.glyphs) {
                glyph.origin.x += node_.bounds.x;
                glyph.origin.y += node_.bounds.y;
            }
            visuals_.commands.emplace_back(std::move(run));
        }
    }

    PaintBuilderState::PrimitiveCommands Take()
    {
        return {std::move(shadows_.commands), std::move(visuals_.commands),
                std::move(overlays_.commands)};
    }

private:
    const RenderNode &node_;
    contracts::ResourceId font_;
    contracts::DisplayList shadows_;
    contracts::DisplayList visuals_;
    contracts::DisplayList overlays_;
};

static PaintBuilderState::PrimitiveCommands PreparePrimitives(const RenderNode &node,
                                                              contracts::ResourceId font)
{
    VisualPrimitiveEmitter emitter(node, font);
    for (const auto &visual : node.visuals.Values()) {
        std::visit(emitter, visual);
    }

    return emitter.Take();
}

std::vector<contracts::PaintScope> Scopes(const contracts::DisplayList &list)
{
    std::vector<contracts::PaintScope> result;
    for (const auto &command : list.commands) {
        std::visit(
            [&result](const auto &value) {
                if constexpr (std::is_constructible_v<contracts::PaintScope, decltype(value)>) {
                    result.emplace_back(value);
                } else {
                    throw std::invalid_argument("Instance context contains a non-scope command");
                }
            },
            command);
    }
    return result;
}

struct PaintTraversal {
    struct Frame {
        contracts::NodeId id;
        std::size_t cursor{};
        enum class Phase { Begin, Primitives, Children, Inner, Outer } phase{Phase::Begin};
        bool to_floating{false};
        PaintBuilderState::Primitives primitives;
        PaintBuilderState::PrimitiveCommands primitive_commands;
        std::unique_ptr<contracts::PaintPublicationWork> publication;
        contracts::DisplayList inner;
    };

    const RenderTree &tree;
    contracts::ResourceId font;
    std::optional<SubtreeOpacity> opacity;
    const bool has_overlays;
    std::vector<contracts::DrawCommand> before_floating;
    std::vector<contracts::DrawCommand> floating_commands;
    contracts::DisplayList result;
    std::vector<Frame> pending;
    std::size_t completed{};
    bool failed{};

    PaintTraversal(const RenderTree &source, contracts::NodeId root, contracts::ResourceId resource,
                   const SubtreeOpacity *selected,
                   std::vector<contracts::DrawCommand> overlays = {})
        : tree(source), font(resource), has_overlays(!overlays.empty()),
          before_floating(std::move(overlays))
    {
        if (!tree.paint_state) {
            throw std::invalid_argument("RenderTree has no paint producer");
        }

        if (selected) {
            opacity = *selected;
        }
        Frame frame;
        frame.id = root;
        pending.push_back(std::move(frame));
    }

    std::size_t Step(std::size_t budget, std::chrono::steady_clock::time_point deadline)
    {
        auto &frame = pending.back();
        const auto &node = tree.Get(frame.id);
        const bool selected = opacity && frame.id == opacity->root;
        auto &state = *tree.paint_state;
        const bool split_floating = has_overlays && !frame.to_floating &&
                                    (frame.id == tree.root || node.has_floating_subtree);
        if (frame.phase == Frame::Phase::Begin) {
            if (!node.visible || node.bounds.width <= 0 || node.bounds.height <= 0 ||
                (selected && opacity->value == 0)) {
                pending.pop_back();
                return 1;
            }

            if (!opacity && !split_floating && state.MatchesSubtree(node, font)) {
                auto cached = state.GetSubtree(frame.id);
                std::vector<contracts::PaintScope> scopes;
                contracts::DisplayList local;
                PushPresentation(node, local);
                auto local_scopes = Scopes(local);
                scopes.insert(scopes.end(), local_scopes.begin(), local_scopes.end());
                if (node.cache_local_ink && !node.presentation_scope) {
                    scopes.emplace_back(contracts::PushOpacity{1.0});
                }

                contracts::DrawCommand command =
                    contracts::PaintInstance{std::move(cached), std::move(scopes)};
                const bool emit_floating = frame.to_floating;
                pending.pop_back();
                auto &output = emit_floating ? floating_commands
                                             : (pending.empty() ? result.commands
                                                                : pending.back().inner.commands);
                output.push_back(std::move(command));
                return 1;
            }

            if (!state.MatchesPrimitives(node, font)) {
                frame.primitive_commands = PreparePrimitives(node, font);
                frame.phase = Frame::Phase::Primitives;
            } else {
                frame.primitives = state.GetPrimitives(frame.id);
                frame.inner.commands.emplace_back(
                    contracts::PaintInstance{frame.primitives[1], {}});
                frame.phase = Frame::Phase::Children;
            }
            return 1;
        }

        if (frame.phase == Frame::Phase::Primitives) {
            if (!frame.publication) {
                frame.publication =
                    state.BeginPublish(frame.id, static_cast<PaintBuilderState::Part>(frame.cursor),
                                       std::move(frame.primitive_commands[frame.cursor]));
                return 1;
            }

            const auto before = frame.publication->CompletedWork();
            if (!frame.publication->Advance(budget, deadline)) {
                return frame.publication->CompletedWork() - before;
            }

            const auto used = std::max<std::size_t>(1, frame.publication->CompletedWork() - before);
            frame.primitives[frame.cursor++] = frame.publication->Result();
            frame.publication.reset();

            if (frame.cursor == frame.primitives.size()) {
                state.RememberPrimitives(node, font, frame.primitives);
                frame.cursor = 0;
                frame.inner.commands.emplace_back(
                    contracts::PaintInstance{frame.primitives[1], {}});
                frame.phase = Frame::Phase::Children;
            }
            return used;
        }

        if (frame.phase == Frame::Phase::Children) {
            if (frame.cursor < node.children.size()) {
                if (pending.size() >= 256) {
                    throw std::invalid_argument("RenderTree paint depth exceeds 256");
                }
                const auto child_id = node.children[frame.cursor++];
                Frame child;
                child.id = child_id;
                child.to_floating =
                    has_overlays && !frame.to_floating && tree.Get(child_id).floating;
                pending.push_back(std::move(child));
            } else {
                if (has_overlays && frame.id == tree.root) {
                    frame.inner.commands.insert(frame.inner.commands.end(),
                                                std::make_move_iterator(before_floating.begin()),
                                                std::make_move_iterator(before_floating.end()));
                    before_floating.clear();
                    frame.inner.commands.insert(frame.inner.commands.end(),
                                                std::make_move_iterator(floating_commands.begin()),
                                                std::make_move_iterator(floating_commands.end()));
                    floating_commands.clear();
                }
                frame.inner.commands.emplace_back(
                    contracts::PaintInstance{frame.primitives[2], {}});
                frame.publication = state.BeginPublish(frame.id, PaintBuilderState::Part::Inner,
                                                       std::move(frame.inner.commands));
                frame.phase = Frame::Phase::Inner;
            }
            return 1;
        }

        const auto before = frame.publication->CompletedWork();
        if (!frame.publication->Advance(budget, deadline)) {
            return frame.publication->CompletedWork() - before;
        }

        const auto used = std::max<std::size_t>(1, frame.publication->CompletedWork() - before);
        auto content = frame.publication->Result();
        frame.publication.reset();

        if (frame.phase == Frame::Phase::Inner) {
            contracts::DisplayList clip;
            if (node.clip) {
                EmitClip(node, clip);
            }

            std::vector<contracts::DrawCommand> outer;
            outer.emplace_back(contracts::PaintInstance{frame.primitives[0], {}});
            outer.emplace_back(contracts::PaintInstance{std::move(content), Scopes(clip)});
            frame.publication = state.BeginPublish(frame.id, PaintBuilderState::Part::Node,
                                                   std::move(outer), node.cache_local_ink);
            frame.phase = Frame::Phase::Outer;
            return used;
        }

        if (!opacity && !split_floating) {
            state.RememberSubtree(node, font, content);
        }

        std::vector<contracts::PaintScope> scopes;
        if (selected && opacity->value < 1) {
            scopes.emplace_back(contracts::PushOpacity{opacity->value});
        }

        contracts::DisplayList local;
        PushPresentation(node, local);
        auto local_scopes = Scopes(local);
        scopes.insert(scopes.end(), local_scopes.begin(), local_scopes.end());

        if (node.cache_local_ink && !node.presentation_scope && !(selected && opacity->value < 1)) {
            scopes.emplace_back(contracts::PushOpacity{1.0});
        }
        contracts::DrawCommand command =
            contracts::PaintInstance{std::move(content), std::move(scopes)};
        const bool emit_floating = frame.to_floating;
        pending.pop_back();
        auto &output = emit_floating
                           ? floating_commands
                           : (pending.empty() ? result.commands : pending.back().inner.commands);
        output.push_back(std::move(command));
        return used;
    }

    bool Advance(std::size_t budget, std::chrono::steady_clock::time_point deadline)
    {
        if (failed) {
            throw std::logic_error("Failed paint traversal cannot resume");
        }
        try {
            while (!pending.empty() && budget && std::chrono::steady_clock::now() < deadline) {
                const auto used = Step(budget, deadline);
                if (!used) {
                    break;
                }
                budget -= used;
                completed += used;
            }
        } catch (...) {
            failed = true;
            throw;
        }
        return pending.empty();
    }
};

void Emit(const RenderTree &tree, contracts::NodeId id, contracts::ResourceId font,
          contracts::DisplayList &list, const SubtreeOpacity *opacity = nullptr)
{
    PaintTraversal work(tree, id, font, opacity);
    while (!work.Advance(1024, std::chrono::steady_clock::time_point::max())) {
    }
    list.commands.insert(list.commands.end(), std::make_move_iterator(work.result.commands.begin()),
                         std::make_move_iterator(work.result.commands.end()));
}

const RenderNode *FindNode(const RenderTree &tree, contracts::NodeId id)
{
    if (!id || id.index >= tree.nodes.size() || tree.nodes[id.index].id != id) {
        return nullptr;
    }
    return &tree.nodes[id.index];
}

bool Drawable(const RenderNode &node)
{
    return node.visible && node.bounds.width > 0 && node.bounds.height > 0;
}

bool FindPath(const RenderTree &tree, contracts::NodeId id, contracts::NodeId target,
              std::vector<contracts::NodeId> &path, std::vector<bool> &visited)
{
    const auto *node = FindNode(tree, id);
    if (!node || !Drawable(*node) || visited[id.index] || path.size() >= 256) {
        return false;
    }
    visited[id.index] = true;
    path.push_back(id);
    if (id == target) {
        return true;
    }
    for (const auto child : node->children) {
        if (FindPath(tree, child, target, path, visited)) {
            return true;
        }
    }
    path.pop_back();
    return false;
}

bool Exportable(const RenderTree &tree, contracts::NodeId id, std::vector<bool> &visited,
                std::size_t depth)
{
    const auto *node = FindNode(tree, id);
    if (!node || visited[id.index] || depth >= 256) {
        return false;
    }

    if (!Drawable(*node)) {
        return true;
    }
    visited[id.index] = true;
    if (node->backdrop_blur > 0 ||
        std::any_of(
            node->visuals.Values().begin(), node->visuals.Values().end(),
            [](const Visual &visual) { return std::holds_alternative<ImageVisual>(visual); })) {
        return false;
    }
    for (const auto child : node->children) {
        if (!Exportable(tree, child, visited, depth + 1)) {
            return false;
        }
    }
    return true;
}

bool FindExportablePath(const RenderTree &tree, contracts::NodeId root,
                        std::vector<contracts::NodeId> &path)
{
    std::vector<bool> visited(tree.nodes.size(), false);
    if (!FindPath(tree, tree.root, root, path, visited)) {
        return false;
    }
    for (const auto ancestor : path) {
        if (tree.Get(ancestor).backdrop_blur > 0) {
            return false;
        }
    }

    std::fill(visited.begin(), visited.end(), false);
    return Exportable(tree, root, visited, 0);
}

void CollectSubtreeImages(const RenderTree &tree, contracts::NodeId id, std::vector<bool> &visited,
                          std::size_t depth, std::vector<contracts::ResourceId> &out)
{
    const auto *node = FindNode(tree, id);
    if (!node || !Drawable(*node) || visited[id.index] || depth >= 256) {
        return;
    }
    visited[id.index] = true;
    for (const auto &visual : node->visuals.Values()) {
        if (const auto *img = std::get_if<ImageVisual>(&visual)) {
            if (img->image && std::find(out.begin(), out.end(), img->image) == out.end()) {
                out.push_back(img->image);
            }
        }
    }
    for (const auto child : node->children) {
        CollectSubtreeImages(tree, child, visited, depth + 1, out);
    }
}
} // namespace

struct DisplayListBuildWork::Impl {
    PaintTraversal traversal;
    bool pruned{}, consumed{};
    PaintBuilderState::PruneCursor prune;

    Impl(const RenderTree &tree, contracts::WindowId window, contracts::ResourceId font,
         std::uint64_t generation, std::vector<contracts::DrawCommand> before_floating)
        : traversal(tree, tree.root, font, nullptr, std::move(before_floating))
    {
        traversal.result.window = window;
        traversal.result.generation = generation;
    }
};

DisplayListBuildWork::DisplayListBuildWork(const RenderTree &tree, contracts::WindowId window,
                                           contracts::ResourceId font, std::uint64_t generation,
                                           std::vector<contracts::DrawCommand> before_floating)
    : impl_(std::make_unique<Impl>(tree, window, font, generation, std::move(before_floating)))
{
}

DisplayListBuildWork::~DisplayListBuildWork() = default;

bool DisplayListBuildWork::Ready() const noexcept
{
    return !impl_->consumed && !impl_->traversal.failed && impl_->pruned &&
           impl_->traversal.pending.empty();
}

std::size_t DisplayListBuildWork::CompletedWork() const noexcept
{
    return impl_->traversal.completed;
}

bool DisplayListBuildWork::Advance(std::size_t budget,
                                   std::chrono::steady_clock::time_point deadline)
{
    if (impl_->consumed || impl_->traversal.failed) {
        throw std::logic_error("Paint result unavailable");
    }
    try {
        while (!impl_->pruned && budget && std::chrono::steady_clock::now() < deadline) {
            impl_->pruned =
                impl_->traversal.tree.paint_state->PruneNext(impl_->traversal.tree, impl_->prune);
            --budget;
            ++impl_->traversal.completed;
        }

        if (impl_->pruned) {
            impl_->traversal.Advance(budget, deadline);
        }
    } catch (...) {
        impl_->traversal.failed = true;
        throw;
    }
    return Ready();
}

contracts::DisplayList DisplayListBuildWork::Take()
{
    if (!Ready()) {
        throw std::logic_error("Paint result is not ready");
    }
    impl_->consumed = true;
    return std::move(impl_->traversal.result);
}

contracts::DisplayList DisplayListBuilder::Build(const RenderTree &tree, contracts::WindowId window,
                                                 contracts::ResourceId font,
                                                 std::uint64_t generation)
{
    DisplayListBuildWork work(tree, window, font, generation);
    while (!work.Advance(1024, std::chrono::steady_clock::time_point::max())) {
    }
    return work.Take();
}

std::optional<SubtreePaint> DisplayListBuilder::CaptureSubtree(const RenderTree &tree,
                                                               contracts::NodeId root,
                                                               contracts::ResourceId font)
{
    std::vector<contracts::NodeId> path;
    if (!FindExportablePath(tree, root, path)) {
        return std::nullopt;
    }

    SubtreePaint paint;
    paint.bounds = tree.Get(root).bounds;
    contracts::DisplayList context;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        const auto &ancestor = tree.Get(path[i]);
        PushPresentation(ancestor, context);
        if (ancestor.clip) {
            EmitClip(ancestor, context);
        }
    }
    paint.context_before = std::move(context.commands);
    context.commands.clear();
    Emit(tree, root, font, context);
    paint.commands = std::move(context.commands);
    // A moved-from vector is valid but its size is unspecified.
    context.commands.clear();
    for (std::size_t i = path.size() - 1; i > 0; --i) {
        PopContext(tree.Get(path[i - 1]), context);
    }
    paint.context_after = std::move(context.commands);
    return paint;
}

std::optional<SubtreePaint>
DisplayListBuilder::CaptureSubtreeContent(const RenderTree &tree, contracts::NodeId root,
                                          contracts::ResourceId font,
                                          std::vector<contracts::ResourceId> *image_ids)
{
    std::vector<contracts::NodeId> path;
    std::vector<bool> visited(tree.nodes.size(), false);
    if (!FindPath(tree, tree.root, root, path, visited) || path.size() < 2) {
        return std::nullopt;
    }

    if (image_ids) {
        std::fill(visited.begin(), visited.end(), false);
        CollectSubtreeImages(tree, root, visited, 0, *image_ids);
    }

    SubtreePaint paint;
    paint.bounds = tree.Get(root).bounds;
    contracts::DisplayList context;
    // Skip path[0] (window root): exit ghosts are injected inside root's own
    // presentation and clip context, preserving window rounded corners.
    for (std::size_t i = 1; i + 1 < path.size(); ++i) {
        const auto &ancestor = tree.Get(path[i]);
        PushPresentation(ancestor, context);
        if (ancestor.clip) {
            EmitClip(ancestor, context);
        }
    }
    paint.context_before = std::move(context.commands);
    context.commands.clear();
    Emit(tree, root, font, context);
    // Strip root's own outer presentation scopes so ExitGhost owns the sole
    // transform/opacity wrapper without double-application on interruption.
    for (auto &cmd : context.commands) {
        if (auto *inst = std::get_if<contracts::PaintInstance>(&cmd)) {
            inst->scopes.clear();
        }
    }
    paint.commands = std::move(context.commands);
    context.commands.clear();
    for (std::size_t i = path.size() - 1; i > 1; --i) {
        PopContext(tree.Get(path[i - 1]), context);
    }
    paint.context_after = std::move(context.commands);
    return paint;
}

std::optional<contracts::DisplayList> DisplayListBuilder::BuildSubtree(const RenderTree &tree,
                                                                       contracts::NodeId root,
                                                                       contracts::WindowId window,
                                                                       contracts::ResourceId font,
                                                                       std::uint64_t generation)
{
    if (!window) {
        return std::nullopt;
    }

    contracts::DisplayList list;
    list.window = window;
    list.generation = generation;
    try {
        const auto paint = CaptureSubtree(tree, root, font);
        if (!paint) {
            return std::nullopt;
        }
        list.commands = paint->context_before;
        list.commands.insert(list.commands.end(), paint->commands.begin(), paint->commands.end());
        list.commands.insert(list.commands.end(), paint->context_after.begin(),
                             paint->context_after.end());

        contracts::ValidateDisplayList(list);
    } catch (const std::invalid_argument &) {
        return std::nullopt;
    }
    return list;
}

std::optional<contracts::DisplayList>
DisplayListBuilder::BuildWithSubtreeOpacity(const RenderTree &tree, contracts::NodeId root,
                                            double opacity, contracts::WindowId window,
                                            contracts::ResourceId font, std::uint64_t generation)
{
    if (!std::isfinite(opacity) || opacity < 0 || opacity > 1) {
        throw std::invalid_argument("Subtree opacity must be finite and in [0,1]");
    }

    if (!window) {
        return std::nullopt;
    }
    std::vector<contracts::NodeId> path;
    if (!FindExportablePath(tree, root, path)) {
        return std::nullopt;
    }

    contracts::DisplayList list;
    list.window = window;
    list.generation = generation;
    const SubtreeOpacity selected{root, opacity};
    try {
        Emit(tree, tree.root, font, list, &selected);

        contracts::ValidateDisplayList(list);
    } catch (const std::invalid_argument &) {
        return std::nullopt;
    }
    return list;
}
} // namespace prism::runtime
