#include "prism/runtime/display_list_builder.hpp"
#include "prism/runtime/dsl_schema.hpp"
#include "prism/runtime/layout_engine.hpp"
#include "prism/runtime/render_tree.hpp"
#include "prism/runtime/scene_snapshot.hpp"
#include "prism/runtime/theme_tokens.hpp"
#include "scene_contour_p.hpp"
#include "scene_p.hpp"
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace prism::runtime {

Scene::~Scene() = default;

void Scene::Invalidate(Dirty affected)
{
    if (Has(affected, Dirty::Layout)) {
        InvalidateTooltipGeometry();
    }
    dirty_ = dirty_ | affected;
    if (Has(affected, Dirty::Layout)) {
        hit_geometry_dirty_ = true;
        input_snapshot_dirty_ = true;
    }
    if (Has(affected, Dirty::Layout) || Has(affected, Dirty::Paint)) {
        ++pixels_revision_;
    }
}

void Scene::AcknowledgeComposite()
{

    dirty_ = static_cast<Dirty>(static_cast<unsigned>(dirty_) &
                                ~static_cast<unsigned>(Dirty::Composite));
}

Scene::Scene(Blueprint root, ShapeText shaper, contracts::ResourceId font,
             std::optional<contracts::ThemeSnapshot> theme, BindingValues initial_models)
    : Scene(EmptyConstruction{}, std::move(shaper), font, std::move(theme))
{
    model_values_ = std::move(initial_models);
    root_ = MakeNode(std::move(root));
    PrepareInteractionTree();
}

Scene::Scene(EmptyConstruction, ShapeText shaper, contracts::ResourceId font,
             std::optional<contracts::ThemeSnapshot> theme)
    : tooltip_state_(std::make_unique<TooltipState>()),
      node_records_(std::make_unique<NodeRecords>()), shaper_(std::move(shaper)), font_(font),
      input_state_(std::make_unique<InputState>()), theme_(std::move(theme))
{
    if (!shaper_) {
        throw std::invalid_argument("Scene requires a text shaper");
    }
    if (theme_) {
        contracts::ValidateTheme(*theme_);
    }
}

const Scene::Node *Scene::Find(contracts::NodeId id) const
{
    if (!id || id.index >= nodes_.size()) {
        return nullptr;
    }
    const Node *node = nodes_[id.index];
    return node && node->id == id ? node : nullptr;
}

Scene::Node *Scene::EditNode(contracts::NodeId id)
{
    const auto *view = Find(id);
    if (!view) {
        return nullptr;
    }
    if (id.index < node_owners_.size() && node_owners_[id.index]) {
        return node_owners_[id.index].get();
    }

    // Publish the writable pointer only after projection and ownership succeed.
    auto node = std::make_unique<Node>(view->Project(*node_records_));
    auto *result = AdoptNode(std::move(node));
    nodes_[id.index] = result;
    return result;
}

const Scene::Node *Scene::Parent(const Node &node) const
{
    return Find(node.topology.Parent());
}

Scene::NodeRange<const Scene::Node> Scene::Children(const Node &node) const
{
    return {this, node.topology.Children()};
}

Scene::NodeRange<Scene::Node> Scene::MutableChildren(const Node &node)
{
    return {this, node.topology.Children()};
}

bool Scene::IsVisible(const Node &node) const
{
    for (const Node *current = &node; current; current = Parent(*current)) {
        if ((IsPopupKind(current->Content().kind) && !current->runtime.popup_token) ||
            (current->Content().kind == Kind::Tooltip && current->id != active_tooltip_) ||
            !current->Content().style.visible ||
            !current->Content().style.FitsViewport(viewport_)) {
            return false;
        }
    }
    return true;
}

contracts::NodeId Scene::RootId() const
{
    return root_ ? root_->id : contracts::NodeId{};
}

contracts::LogicalRect Scene::Bounds(contracts::NodeId id) const
{
    const Node *node = Find(id);
    return node ? node->layout.bounds : contracts::LogicalRect{};
}

bool Scene::IsVisible(contracts::NodeId id) const
{
    const auto *node = Find(id);
    return node && IsVisible(*node);
}

bool Scene::SetSlot(std::string_view name, std::string value)
{
    return SetBinding(name, std::move(value));
}

bool Scene::AcceptsBinding(std::string_view name, const PropertyValue &value) const
{
    if (!AcceptsModel(name, value)) {
        return false;
    }
    auto it = bindings_.find(std::string(name));
    if (it == bindings_.end()) {
        return HasModel(name);
    }
    for (const auto &target : it->second) {
        const auto *node = Find(target.node);
        if (!node) {
            return false;
        }
        const auto *property = NodeProperty(*node, target.property);
        if (!property || !(property->sources & SourceBit(ValueSource::Model)) ||
            !CanSetNodeProperty(*node, target.property, value)) {
            return false;
        }
    }
    return true;
}

bool Scene::SetBinding(std::string_view name, PropertyValue value)
{
    if (!AcceptsBinding(name, value)) {
        return false;
    }
    bool changed = false;
    if (HasModel(name)) {
        auto &current = model_values_.at(std::string(name));
        changed = current != value;
        current = value;
        if (changed) {
            ++transaction_revision_;
        }
    }
    auto it = bindings_.find(std::string(name));
    if (it == bindings_.end()) {
        return changed;
    }
    const auto now = AnimationNowNs();
    for (const auto &target : it->second) {
        changed = SetPropertyAt(target.node, target.property, value, now) || changed;
    }
    return changed;
}

bool Scene::SetProperty(contracts::NodeId id, DslProperty property, PropertyValue value)
{
    return SetPropertyAt(id, property, std::move(value), AnimationNowNs());
}

bool Scene::SetPropertyAt(contracts::NodeId id, DslProperty property, PropertyValue value,
                          std::uint64_t now)
{
    const Node *current = Find(id);
    if (!current || !CanSetNodeProperty(*current, property, value)) {
        return false;
    }
    if (property == DslProperty::Enabled) {
        return SetEnabled(id, std::get<bool>(value));
    }

    const auto previous = CurrentProperty(*current, property);
    if (previous == value) {
        return false;
    }

    Node *node = EditNode(id);
    if (property == DslProperty::Action || property == DslProperty::SelectedKey) {
        PrepareInputGeometry();
        input_snapshot_dirty_ = true;
    }
    const bool was_visible = IsVisible(*node);
    const bool state_property = IsStateProperty(*node, property);
    const bool animated =
        !state_property && RetargetPresentation(*node, property, previous, value, now);
    node->EditContent().authored.SetAuthored(property, value);
    ApplyCachedProperty(*node, property, value);
    ReconcileOwnerModal();
    if (property == DslProperty::SelectedKey || property == DslProperty::Checked) {
        state_styles_dirty_ = true;
    }
    if (state_property) {
        ResolveNodeStateTargets(*node, now, true);
    }
    if (property == DslProperty::Source) {
        node->EditContent().image_ready = false;
        node->EditContent().intrinsic_size = {};
    }
    ++transaction_revision_;
    // Retain all state while concealed, including cache revisions and resolved
    // style overrides. Revealing any ancestor triggers a full layout/snapshot.
    // A child becoming locally visible under a hidden parent stays concealed.
    if (!was_visible && !IsVisible(*node)) {
        ++node->revision;
        ReconcilePopup();
        return true;
    }
    if (was_visible && !IsVisible(*node)) {
        CancelHiddenAnimations();
    }
    if (property == DslProperty::Visible || property == DslProperty::Checked ||
        property == DslProperty::SelectedKey ||
        (node->Content().kind == Kind::Slider && property == DslProperty::Value)) {
        ReconcileInput();
    } else if (property == DslProperty::Action) {
        RefreshInputGeometry();
    }
    const Dirty affected = NodeProperty(*node, property)->affects;
    const bool input_shape =
        Has(affected, Dirty::Layout) || property == DslProperty::Radius ||
        property == DslProperty::Clip || property == DslProperty::Overflow ||
        property == DslProperty::InputShape ||
        (property == DslProperty::Background && bool(std::get<contracts::Color>(previous).a) !=
                                                    bool(std::get<contracts::Color>(value).a)) ||
        (property == DslProperty::BackdropBlur &&
         (std::get<double>(previous) > 0) != (std::get<double>(value) > 0)) ||
        (property == DslProperty::Action &&
         std::get<std::string>(previous).empty() != std::get<std::string>(value).empty());
    if (input_shape) {
        input_dirty_ = true;
    }
    if (property == DslProperty::Radius || property == DslProperty::Clip ||
        property == DslProperty::Overflow || property == DslProperty::InputShape) {
        hit_geometry_dirty_ = true;
    }
    if (!animated) {
        ++node->revision;
        Invalidate(affected |
                   ((input_shape && affected == Dirty::None) || property == DslProperty::Action
                        ? Dirty::Composite
                        : Dirty::None));
    }
    return true;
}

bool Scene::SetViewport(contracts::LogicalSize size)
{
    if (!scene_detail::ValidSize(size)) {
        return false;
    }
    if (viewport_.width != size.width || viewport_.height != size.height) {
        viewport_ = size;
        ReconcileOwnerModal();
        CancelHiddenAnimations();
        ++transaction_revision_;
        input_dirty_ = true;
        Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
    }
    return true;
}

bool Scene::SetBackground(contracts::NodeId id, contracts::Color color)
{
    return SetProperty(id, DslProperty::Background, color);
}

bool Scene::ImageReady(contracts::ResourceId image, contracts::LogicalSize intrinsic_size)
{
    if (!image || !scene_detail::ValidSize(intrinsic_size)) {
        return false;
    }
    bool changed = false;
    for (const Node *node : nodes_) {
        if (!node || node->Content().kind != Kind::Image || node->Content().image != image) {
            continue;
        }
        if (!node->Content().image_ready ||
            node->Content().intrinsic_size.width != intrinsic_size.width ||
            node->Content().intrinsic_size.height != intrinsic_size.height) {
            const bool affects_layout =
                node->Content().style.width <= 0 || node->Content().style.height <= 0;
            auto *editable = EditNode(node->id);
            editable->EditContent().intrinsic_size = intrinsic_size;
            editable->EditContent().image_ready = true;
            input_dirty_ = true;
            ++editable->revision;
            if (node && IsVisible(*node)) {
                Invalidate(Dirty::Paint | (affects_layout ? Dirty::Layout : Dirty::None));
            }
            changed = true;
        }
    }
    return changed;
}

std::optional<contracts::DisplayList> Scene::Build(contracts::WindowId window)
{
    ReconcileTooltipAvailability();
    ReconcileOwnerModal();
    ReconcilePopup();
    ResolveInteractionStyles();
    ++build_calls_;
    if (!root_ || !window || !scene_detail::ValidSize(viewport_)) {
        return std::nullopt;
    }
    input_snapshot_dirty_ = input_snapshot_dirty_ || hit_geometry_dirty_;
    if (!Has(dirty_, Dirty::Layout) && !Has(dirty_, Dirty::Paint)) {
        UpdateInputSnapshot();
        return std::nullopt;
    }

    if (hit_geometry_dirty_) {
        PrepareInputGeometry();
    }
    const bool layout_changed = Has(dirty_, Dirty::Layout);
    SceneSnapshot snapshot =
        CaptureSnapshot(layout_changed ? SnapshotMode::ForLayout : SnapshotMode::Resolved);
    if (layout_changed) {
        LayoutEngine::Compute(snapshot, viewport_, shaper_);
    }

    PrepareSceneContours(snapshot);
    if (layout_changed) {
        ApplyResolvedLayout(snapshot);
    }
    for (const auto &item : snapshot.nodes) {
        if (!item.id) {
            continue;
        }
        const Node *node = Find(item.id);
        const auto &content = node->Content();
        if (content.contour != item.contour || content.contour_request != item.contour_request ||
            content.contour_prepared != item.contour_prepared ||
            content.popup_placement != item.popup_placement) {
            auto &changed = EditNode(node->id)->EditContent();
            changed.contour = item.contour;
            changed.contour_request = item.contour_request;
            changed.contour_prepared = item.contour_prepared;
            changed.popup_placement = item.popup_placement;
        }
    }

    if (const auto *popup = Find(active_popup_);
        popup && (popup->layout.bounds.width <= 0 || popup->layout.bounds.height <= 0)) {
        snapshot.Get(popup->id).style.visible = false;
        ClosePopup(PopupCloseReason::Unavailable);
    }
    if (const auto *tooltip = Find(active_tooltip_);
        tooltip && (!snapshot.Get(tooltip->id).style.visible || tooltip->layout.bounds.width <= 0 ||
                    tooltip->layout.bounds.height <= 0)) {
        snapshot.Get(tooltip->id).style.visible = false;
        HideTooltip(true);
    }

    if (hit_geometry_dirty_) {
        RefreshInputGeometry();
        ResolveInteractionStyles();
        hit_geometry_dirty_ = false;
        for (auto &item : snapshot.nodes) {
            if (const auto *node = Find(item.id)) {
                item.interaction = State(item.id);
                item.revision = node->revision;
                ApplyPresentation(*node, item);
            }
        }
    }

    for (auto &item : snapshot.nodes) {
        if (auto *node = Find(item.id);
            node && IsVisible(*node) &&
            (node->Content().kind == Kind::TextField || node->Content().kind == Kind::TextArea)) {
            PrepareTextVisual(*EditNode(node->id), item);
        }
    }
    UpdateInputSnapshot();
    ApplyPopupScrollOffsets(snapshot);
    ApplyScrollVisuals(snapshot);
    ApplySliderVisuals(snapshot);

    const auto native_root = NativeSurfaceRoot();
    const bool separate_surface = HasPopupSurfacePresentation();
    const bool native_visible = native_root ? snapshot.Get(native_root).style.visible : false;
    if (separate_surface) {
        snapshot.Get(native_root).style.visible = false;
    }
    auto next = RenderTreeBuilder::Build(snapshot, render_tree_.get());
    if (separate_surface) {
        snapshot.Get(native_root).style.visible = native_visible;
    }
    if (!paint_state_) {
        paint_state_ = MakePaintBuilderState();
    }
    next.paint_state = paint_state_;

    auto list = DisplayListBuilder::Build(next, window, font_, generation_ + 1);
    // The root render tree owns its values. Transfer the resolved parent-space
    // snapshot to the child after root exclusion, without copying the Scene.
    auto popup_snapshot = native_root ? std::make_shared<const SceneSnapshot>(std::move(snapshot))
                                      : std::shared_ptr<const SceneSnapshot>{};
    render_tree_ = std::make_unique<RenderTree>(std::move(next));
    popup_snapshot_ = std::move(popup_snapshot);
    popup_surface_source_.reset();
    popup_snapshot_window_ = window;
    popup_snapshot_revision_ = transaction_revision_;
    popup_snapshot_pixels_revision_ = pixels_revision_;
    ++generation_;

    dirty_ = Has(dirty_, Dirty::Composite) ? Dirty::Composite : Dirty::None;
    return list;
}

} // namespace prism::runtime
