#include "prism/tree/tree_engine.hpp"

#include "prism/contracts/layout_snapshot.hpp"
#include "prism/wm/window.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace prism::tree {
namespace {

constexpr float kAutoSplitAspectThreshold = 1.15f;
constexpr float kSoftMinTileExtent = 260.0f;
constexpr double kMasterFraction = 0.58;
constexpr double kStackFraction = 0.42;
constexpr double kMinBoundaryRatio = 0.15;
constexpr double kMaxBoundaryRatio = 0.85;
constexpr double kSnapThreshold = 0.02;

using NodeList = std::vector<std::shared_ptr<TreeNode>>;

struct PresetBuildContext {
    const std::shared_ptr<ContainerNode> &root;
    const NodeList &views;
    std::size_t remaining_capacity;

    bool TryConsumeCapacity(std::size_t count) noexcept
    {
        if (remaining_capacity < count) {
            return false;
        }
        remaining_capacity -= count;
        return true;
    }
};

const wm::Window *FindWindowByIdRecursive(const TreeNode *node, std::uint64_t node_id) noexcept
{
    if (!node) {
        return nullptr;
    }
    if (node->GetNodeId() == node_id) {
        return node->IsView() ? node->GetWindow().get() : nullptr;
    }
    for (const auto &child : node->GetChildren()) {
        if (const wm::Window *found = FindWindowByIdRecursive(child.get(), node_id)) {
            return found;
        }
    }
    return nullptr;
}

std::shared_ptr<TreeNode> FindNodeRecursive(const std::shared_ptr<TreeNode> &node,
                                            std::uint64_t node_id)
{
    if (!node) {
        return nullptr;
    }
    if (node->GetNodeId() == node_id) {
        return node;
    }
    for (const auto &child : node->GetChildren()) {
        if (auto found = FindNodeRecursive(child, node_id)) {
            return found;
        }
    }
    return nullptr;
}

std::shared_ptr<ContainerNode> FindBoundaryParentRecursive(const std::shared_ptr<TreeNode> &node,
                                                           std::uint64_t boundary_id)
{
    if (!node) {
        return nullptr;
    }
    if (auto container = std::dynamic_pointer_cast<ContainerNode>(node)) {
        for (const auto &boundary : container->GetBoundaries()) {
            if (boundary.id == boundary_id) {
                return container;
            }
        }
    }
    for (const auto &child : node->GetChildren()) {
        if (auto found = FindBoundaryParentRecursive(child, boundary_id)) {
            return found;
        }
    }
    return nullptr;
}

void EqualizeRecursive(const std::shared_ptr<TreeNode> &node)
{
    auto container = std::dynamic_pointer_cast<ContainerNode>(node);
    if (!container) {
        return;
    }
    const auto &children = container->GetChildren();
    if (children.empty()) {
        return;
    }
    const double share = 1.0 / static_cast<double>(children.size());
    for (const auto &child : children) {
        child->SetFractions(share, share);
        EqualizeRecursive(child);
    }
}

void ClearContainerChildren(const std::shared_ptr<ContainerNode> &container)
{
    while (!container->GetChildren().empty()) {
        auto child = container->GetChildren().back();
        if (auto sub = std::dynamic_pointer_cast<ContainerNode>(child)) {
            ClearContainerChildren(sub);
        }
        container->RemoveChild(child);
    }
}

double ApplyMagneticSnap(double ratio) noexcept
{
    constexpr std::array<double, 3> kSnaps = {1.0 / 3.0, 0.5, 2.0 / 3.0};
    for (double target : kSnaps) {
        if (std::abs(ratio - target) <= kSnapThreshold) {
            return target;
        }
    }
    return ratio;
}

void PruneUpward(const std::shared_ptr<TreeNode> &start,
                 const std::shared_ptr<WorkspaceNode> &workspace)
{
    auto cur = start;
    while (cur && cur->type == NodeType::Container) {
        auto con = std::dynamic_pointer_cast<ContainerNode>(cur);
        auto next_p = cur->GetParent();
        if (con && workspace && con != workspace->GetRootContainer() && !con->AutoPrune()) {
            break;
        }
        cur = next_p;
    }
    if (auto con = std::dynamic_pointer_cast<ContainerNode>(start)) {
        con->NormalizeFractions();
    }
}

Direction DropZoneToDirection(BlueprintDropZone zone) noexcept
{
    switch (zone) {
    case BlueprintDropZone::Left:
        return Direction::Left;
    case BlueprintDropZone::Up:
        return Direction::Up;
    case BlueprintDropZone::Down:
        return Direction::Down;
    case BlueprintDropZone::Right:
    case BlueprintDropZone::Center:
        return Direction::Right;
    }
    return Direction::Right;
}

void AppendVerticalGroup(PresetBuildContext &ctx, std::size_t begin, std::size_t end)
{
    if (begin >= end) {
        return;
    }
    const std::size_t count = end - begin;
    if (count == 1 || !ctx.TryConsumeCapacity(1)) {
        for (std::size_t i = begin; i < end; ++i) {
            ctx.root->AddChild(ctx.views[i]);
        }
        return;
    }

    auto column = std::make_shared<ContainerNode>(LayoutMode::SplitVertical);
    ctx.root->AddChild(column);
    for (std::size_t i = begin; i < end; ++i) {
        column->AddChild(ctx.views[i]);
    }
}

void BuildColumnsPreset(PresetBuildContext &ctx)
{
    ctx.root->SetLayoutMode(LayoutMode::SplitHorizontal);
    for (const auto &view : ctx.views) {
        ctx.root->AddChild(view);
    }
    EqualizeRecursive(ctx.root);
}

void BuildRowsPreset(PresetBuildContext &ctx)
{
    ctx.root->SetLayoutMode(LayoutMode::SplitVertical);
    for (const auto &view : ctx.views) {
        ctx.root->AddChild(view);
    }
    EqualizeRecursive(ctx.root);
}

void BuildMasterStackPreset(PresetBuildContext &ctx)
{
    ctx.root->SetLayoutMode(LayoutMode::SplitHorizontal);
    ctx.root->AddChild(ctx.views[0]);
    AppendVerticalGroup(ctx, 1, ctx.views.size());
    EqualizeRecursive(ctx.root);
    if (ctx.root->GetChildren().size() == 2) {
        ctx.root->GetChildren()[0]->SetFractions(kMasterFraction, 1.0);
        ctx.root->GetChildren()[1]->SetFractions(kStackFraction, 1.0);
    }
}

void BuildGridPreset(PresetBuildContext &ctx)
{
    const std::size_t n = ctx.views.size();
    const std::size_t cols =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(std::sqrt(double(n)))));
    const std::size_t base_per_col = n / cols;
    const std::size_t extra = n % cols;

    ctx.root->SetLayoutMode(LayoutMode::SplitHorizontal);
    std::size_t cursor = 0;
    for (std::size_t c = 0; c < cols && cursor < n; ++c) {
        const std::size_t count = base_per_col + (c < extra ? 1 : 0);
        AppendVerticalGroup(ctx, cursor, std::min(n, cursor + count));
        cursor += count;
    }
    EqualizeRecursive(ctx.root);
}

void BuildAutoBspPreset(PresetBuildContext &ctx)
{
    const std::size_t n = ctx.views.size();
    if (n == 2) {
        BuildColumnsPreset(ctx);
        return;
    }
    if (n == 3) {
        BuildMasterStackPreset(ctx);
        return;
    }

    ctx.root->SetLayoutMode(LayoutMode::SplitHorizontal);
    const std::size_t left_count = n / 2;
    AppendVerticalGroup(ctx, 0, left_count);
    AppendVerticalGroup(ctx, left_count, n);
    EqualizeRecursive(ctx.root);
}

using PresetBuilderFn = void (*)(PresetBuildContext &);

struct PresetBuilderEntry {
    WorkspacePreset preset;
    PresetBuilderFn build;
};

constexpr std::array<PresetBuilderEntry, 5> kPresetBuilders = {{
    {WorkspacePreset::AutoBsp, &BuildAutoBspPreset},
    {WorkspacePreset::MasterStack, &BuildMasterStackPreset},
    {WorkspacePreset::Columns, &BuildColumnsPreset},
    {WorkspacePreset::Rows, &BuildRowsPreset},
    {WorkspacePreset::Grid, &BuildGridPreset},
}};

PresetBuilderFn FindPresetBuilder(WorkspacePreset preset) noexcept
{
    for (const auto &entry : kPresetBuilders) {
        if (entry.preset == preset) {
            return entry.build;
        }
    }
    return &BuildAutoBspPreset;
}

void WrapRootChildInVerticalColumn(const std::shared_ptr<ContainerNode> &root,
                                   std::size_t child_index, const std::shared_ptr<ViewNode> &view,
                                   double left_fraction, double right_fraction)
{
    auto existing_child = root->GetChildren()[child_index];
    auto column = std::make_shared<ContainerNode>(LayoutMode::SplitVertical);
    root->ReplaceChild(existing_child, column);
    column->AddChild(existing_child);
    column->AddChild(view);
    existing_child->SetFractions(1.0, 0.5);
    view->SetFractions(1.0, 0.5);
    root->GetChildren()[0]->SetFractions(left_fraction, 1.0);
    root->GetChildren()[1]->SetFractions(right_fraction, 1.0);
}

std::shared_ptr<ViewNode> TryInsertStructuredAutoBsp(const std::shared_ptr<ContainerNode> &root,
                                                     std::size_t existing_count,
                                                     const std::shared_ptr<wm::Window> &win,
                                                     bool has_fission_capacity)
{
    if (existing_count == 1) {
        auto view = std::make_shared<ViewNode>(win);
        root->SetLayoutMode(LayoutMode::SplitHorizontal);
        root->AddChild(view);
        root->GetChildren()[0]->SetFractions(0.5, 1.0);
        root->GetChildren()[1]->SetFractions(0.5, 1.0);
        return view;
    }

    const bool two_slot_h_root =
        root->GetLayoutMode() == LayoutMode::SplitHorizontal && root->GetChildren().size() == 2;
    if (!two_slot_h_root || !has_fission_capacity) {
        return nullptr;
    }

    if (existing_count == 2 && root->GetChildren()[1]->IsView()) {
        auto view = std::make_shared<ViewNode>(win);
        WrapRootChildInVerticalColumn(root, 1, view, kMasterFraction, kStackFraction);
        return view;
    }

    if (existing_count == 3 && root->GetChildren()[0]->IsView() &&
        root->GetChildren()[1]->IsContainer()) {
        auto view = std::make_shared<ViewNode>(win);
        WrapRootChildInVerticalColumn(root, 0, view, 0.5, 0.5);
        return view;
    }

    return nullptr;
}

std::optional<Direction> ChooseAdaptiveSplitDirection(const core::Rect &bounds) noexcept
{
    const bool prefer_horizontal = bounds.width >= bounds.height * kAutoSplitAspectThreshold;
    const bool h_comfortable =
        (bounds.width <= 1.0f) || (bounds.width * 0.5f >= kSoftMinTileExtent);
    const bool v_comfortable =
        (bounds.height <= 1.0f) || (bounds.height * 0.5f >= kSoftMinTileExtent);

    if (!h_comfortable && !v_comfortable) {
        return std::nullopt;
    }
    if (prefer_horizontal) {
        return h_comfortable ? Direction::Right : Direction::Down;
    }
    return v_comfortable ? Direction::Down : Direction::Right;
}

} // namespace

std::shared_ptr<TreeNode> TreeEngine::FindNodeById(std::uint64_t node_id) const
{
    if (!node_id) {
        return nullptr;
    }
    for (const auto &ws : workspaces_) {
        if (auto found = FindNodeRecursive(ws, node_id)) {
            return found;
        }
    }
    return nullptr;
}

const wm::Window *TreeEngine::FindWindowByNodeId(std::uint64_t node_id) const noexcept
{
    if (!node_id) {
        return nullptr;
    }
    for (const auto &ws : workspaces_) {
        if (const wm::Window *found = FindWindowByIdRecursive(ws.get(), node_id)) {
            return found;
        }
    }
    return nullptr;
}

std::shared_ptr<ViewNode> TreeEngine::InsertWindowAuto(std::shared_ptr<wm::Window> win)
{
    if (!win || !active_workspace_) {
        return nullptr;
    }

    if (auto empty_slot = FindFirstInteractivePlaceholder(active_workspace_)) {
        empty_slot->BindWindow(std::move(win));
        SetFocus(empty_slot);
        return empty_slot;
    }

    if (!HasNodeCapacity(1)) {
        return nullptr;
    }

    auto root = active_workspace_->GetRootContainer();
    NodeList existing;
    active_workspace_->CollectViews(existing);

    if (existing.empty()) {
        auto view = std::make_shared<ViewNode>(win);
        root->SetLayoutMode(LayoutMode::SplitHorizontal);
        root->AddChild(view);
        root->NormalizeFractions();
        SetFocus(view);
        return view;
    }

    const WorkspacePreset preset = active_workspace_->GetPreset();
    switch (preset) {
    case WorkspacePreset::Columns:
        root->SetLayoutMode(LayoutMode::SplitHorizontal);
        return InsertWindow(win, Direction::Right, existing.back());
    case WorkspacePreset::Rows:
        root->SetLayoutMode(LayoutMode::SplitVertical);
        return InsertWindow(win, Direction::Down, existing.back());
    case WorkspacePreset::MasterStack:
    case WorkspacePreset::Grid: {
        auto view = std::make_shared<ViewNode>(win);
        root->AddChild(view);
        ApplyWorkspacePreset(preset);
        SetFocus(view);
        return view;
    }
    case WorkspacePreset::AutoBsp:
        break;
    }

    if (auto view = TryInsertStructuredAutoBsp(root, existing.size(), win, HasNodeCapacity(2))) {
        SetFocus(view);
        return view;
    }

    auto target = focused_node_.lock();
    if (!target || target->GetWorkspace() != active_workspace_ || !target->IsView()) {
        target = existing.back();
    }

    const auto split_dir = ChooseAdaptiveSplitDirection(target->GetBounds());
    if (!split_dir) {
        if (GroupTabbed(target, win)) {
            return FindViewForWindow(win);
        }
        return InsertWindow(win, Direction::Right, target);
    }

    return InsertWindow(win, *split_dir, target);
}

bool TreeEngine::ApplyWorkspacePreset(WorkspacePreset preset)
{
    if (!active_workspace_) {
        return false;
    }

    active_workspace_->SetPreset(preset);
    auto root = active_workspace_->GetRootContainer();
    NodeList views;
    active_workspace_->CollectViews(views);
    auto previous_focus = focused_node_.lock();

    if (views.empty()) {
        root->SetLayoutMode(preset == WorkspacePreset::Rows ? LayoutMode::SplitVertical
                                                            : LayoutMode::SplitHorizontal);
        return true;
    }

    ClearContainerChildren(root);
    for (auto &v : views) {
        v->SetFractions(0.0, 0.0);
    }

    if (views.size() == 1) {
        root->SetLayoutMode(preset == WorkspacePreset::Rows ? LayoutMode::SplitVertical
                                                            : LayoutMode::SplitHorizontal);
        root->AddChild(views[0]);
        root->NormalizeFractions();
    } else {
        const std::size_t remaining = revisions_->nodes < contracts::kMaxLayoutNodes
                                          ? (contracts::kMaxLayoutNodes - revisions_->nodes)
                                          : 0;
        PresetBuildContext ctx{root, views, remaining};
        FindPresetBuilder(preset)(ctx);
    }

    if (previous_focus && previous_focus->GetWorkspace() == active_workspace_) {
        SetFocus(previous_focus);
    } else {
        SetFocus(views.front());
    }
    return true;
}

bool TreeEngine::MoveNodeRelative(std::uint64_t source_id, std::uint64_t target_id,
                                  BlueprintDropZone zone)
{
    if (!source_id || !target_id || source_id == target_id || !active_workspace_) {
        return false;
    }

    auto source = FindNodeById(source_id);
    auto target = FindNodeById(target_id);
    if (!source || !target || !source->IsView() || !target->IsView() || !source->GetWindow() ||
        !target->GetWindow() || source->GetWorkspace() != active_workspace_ ||
        target->GetWorkspace() != active_workspace_) {
        return false;
    }

    if (zone == BlueprintDropZone::Center) {
        return SwapNodes(source, target);
    }

    auto old_parent = source->GetParent();
    if (!old_parent) {
        return false;
    }

    const Direction dir = DropZoneToDirection(zone);
    const LayoutMode desired = (dir == Direction::Left || dir == Direction::Right)
                                   ? LayoutMode::SplitHorizontal
                                   : LayoutMode::SplitVertical;

    old_parent->RemoveChild(source);
    PruneUpward(old_parent, active_workspace_);
    source->SetFractions(0.0, 0.0);

    auto target_parent = target->GetParentContainer();
    if (!target_parent) {
        active_workspace_->GetRootContainer()->AddChild(source);
        active_workspace_->GetRootContainer()->NormalizeFractions();
        SetFocus(source);
        return true;
    }

    const bool insert_after = (dir == Direction::Right || dir == Direction::Down);
    if (target_parent->GetLayoutMode() == desired) {
        const int idx = target_parent->GetChildIndex(target);
        target_parent->AddChild(source, insert_after ? idx + 1 : idx);
        target_parent->NormalizeFractions();
    } else if (target_parent->GetChildren().size() == 1) {
        target_parent->SetLayoutMode(desired);
        target_parent->AddChild(source, insert_after ? 1 : 0);
        target_parent->NormalizeFractions();
    } else if (HasNodeCapacity(1)) {
        auto fission = std::make_shared<ContainerNode>(desired);
        fission->SetFractions(target->GetWidthFraction(), target->GetHeightFraction());
        target_parent->ReplaceChild(target, fission);
        fission->AddChild(insert_after ? target : source);
        fission->AddChild(insert_after ? source : target);
        fission->NormalizeFractions();
        target_parent->NormalizeFractions();
    } else {
        active_workspace_->GetRootContainer()->AddChild(source);
        active_workspace_->GetRootContainer()->NormalizeFractions();
    }

    SetFocus(source);
    return true;
}

bool TreeEngine::FlipContainerAxis(std::uint64_t boundary_or_container_id)
{
    if (!active_workspace_) {
        return false;
    }

    std::shared_ptr<ContainerNode> container;
    if (!boundary_or_container_id) {
        container = active_workspace_->GetRootContainer();
    } else {
        if (auto node = FindNodeById(boundary_or_container_id)) {
            container = std::dynamic_pointer_cast<ContainerNode>(node);
            if (!container) {
                container = node->GetParentContainer();
            }
        }
        if (!container) {
            container = FindBoundaryParentRecursive(active_workspace_->GetRootContainer(),
                                                    boundary_or_container_id);
        }
    }

    if (!container || container->GetWorkspace() != active_workspace_) {
        return false;
    }

    const LayoutMode next = container->GetLayoutMode() == LayoutMode::SplitHorizontal
                                ? LayoutMode::SplitVertical
                                : LayoutMode::SplitHorizontal;
    container->SetLayoutMode(next);
    EqualizeRecursive(container);
    return true;
}

bool TreeEngine::SetBoundaryRatio(std::uint64_t boundary_id, double ratio,
                                  const TreeLayoutConfig &config)
{
    if (!boundary_id || !std::isfinite(ratio) || !active_workspace_) {
        return false;
    }

    const auto range = GetBoundaryRange(boundary_id, config);
    if (!range || !range->feasible) {
        return false;
    }

    auto parent = FindBoundaryParentRecursive(active_workspace_->GetRootContainer(), boundary_id);
    if (!parent) {
        return false;
    }

    const auto &boundaries = parent->GetBoundaries();
    const auto &children = parent->GetChildren();
    std::size_t index = boundaries.size();
    for (std::size_t i = 0; i < boundaries.size(); ++i) {
        if (boundaries[i].id == boundary_id) {
            index = i;
            break;
        }
    }
    if (index >= boundaries.size() || index + 1 >= children.size()) {
        return false;
    }

    const double clamped =
        ApplyMagneticSnap(std::clamp(ratio, kMinBoundaryRatio, kMaxBoundaryRatio));
    const core::Rect parent_b = parent->GetBounds();
    const core::Rect before_b = children[index]->GetBounds();
    const core::Rect after_b = children[index + 1]->GetBounds();
    const bool horizontal = parent->GetLayoutMode() == LayoutMode::SplitHorizontal;
    const double parent_origin = horizontal ? parent_b.x : parent_b.y;
    const double pair_start = (horizontal ? before_b.x : before_b.y) - parent_origin;
    const double pair_end =
        (horizontal ? (after_b.x + after_b.width) : (after_b.y + after_b.height)) - parent_origin;
    const double pair_span = std::max(1.0, pair_end - pair_start);
    const double target_pos =
        std::clamp(pair_start + pair_span * clamped, range->minimum, range->maximum);

    return ApplyBoundary(boundary_id, target_pos, config);
}

bool TreeEngine::EqualizeWorkspace()
{
    if (!active_workspace_) {
        return false;
    }

    EqualizeRecursive(active_workspace_->GetRootContainer());
    return true;
}

} // namespace prism::tree
