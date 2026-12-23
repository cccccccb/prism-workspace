#include "scene_p.hpp"
#include "scene_popup_surface_p.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <new>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
static bool IntegerRect(const contracts::LogicalRect &rect)
{
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && std::floor(rect.x) == rect.x &&
           std::floor(rect.y) == rect.y && std::floor(rect.width) == rect.width &&
           std::floor(rect.height) == rect.height && std::abs(rect.x) <= 8192 &&
           std::abs(rect.y) <= 8192 && rect.width > 0 && rect.width <= 4096 && rect.height > 0 &&
           rect.height <= 4096;
}

static PopupSurfaceRequest Metadata(PopupSurfaceRequest request)
{
    request.source.reset();
    return request;
}

static bool RequiresBackdrop(const SceneSnapshot &snapshot, contracts::NodeId id)
{
    const auto &node = snapshot.Get(id);
    if (!node.style.visible) {
        return false;
    }
    if (node.style.backdrop_blur > 0) {
        return true;
    }
    for (auto child : node.children) {
        if (RequiresBackdrop(snapshot, child)) {
            return true;
        }
    }
    return false;
}

constexpr std::array<PopupSurfaceController::ControlDescriptor, PopupSurfaceController::kKindCount>
PopupSurfaceController::MakeControlDescriptors() noexcept
{
    std::array<ControlDescriptor, kKindCount> table{};
    table[static_cast<std::size_t>(Kind::Slider)] = {
        true,
        &PopupSurfaceController::ExtractSliderFraction,
        &PopupSurfaceController::ExtractSliderPartRole,
    };
    table[static_cast<std::size_t>(Kind::ScrollView)] = {
        true,
        nullptr,
        &PopupSurfaceController::ExtractScrollPartRole,
    };
    return table;
}

const PopupSurfaceController::ControlDescriptor &
PopupSurfaceController::DescriptorFor(Kind kind) noexcept
{
    static constexpr auto kTable = MakeControlDescriptors();
    const auto index = static_cast<std::size_t>(kind);
    return index < kTable.size() ? kTable[index] : kTable[0];
}

double PopupSurfaceController::ExtractSliderFraction(const Scene &scene, const Scene::Node &node)
{
    const auto &domain = node.Content().number_domain;
    return std::clamp((scene.SliderPresentedValue(node) - domain.minimum) /
                          (domain.maximum - domain.minimum),
                      0.0, 1.0);
}

std::optional<PopupControlRole>
PopupSurfaceController::ExtractSliderPartRole(const Scene::Node &node) noexcept
{
    switch (node.Content().slider_part) {
    case SliderPart::Thumb:
        return PopupControlRole::Thumb;
    case SliderPart::Fill:
        return PopupControlRole::Fill;
    case SliderPart::Track:
        return PopupControlRole::Track;
    case SliderPart::None:
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<PopupControlRole>
PopupSurfaceController::ExtractScrollPartRole(const Scene::Node &node) noexcept
{
    switch (node.Content().scroll_part) {
    case ScrollPart::Thumb:
        return PopupControlRole::Thumb;
    case ScrollPart::Track:
        return PopupControlRole::Track;
    case ScrollPart::None:
        return std::nullopt;
    }
    return std::nullopt;
}

void PopupSurfaceController::CollectSubtreeControls(const Scene &scene, const Scene::Node &node,
                                                    std::vector<PopupControlLayout> &controls)
{
    const auto &descriptor = DescriptorFor(node.Content().kind);
    if (descriptor.supported) {
        PopupControlLayout control;
        control.owner = node.id;
        if (descriptor.extract_fraction) {
            control.slider_fraction = descriptor.extract_fraction(scene, node);
        }
        for (const auto *child : scene.Children(node)) {
            if (const auto role = descriptor.extract_part_role(*child)) {
                control.parts.push_back({child->id, *role, scene.IsVisible(*child)});
            }
        }
        controls.push_back(std::move(control));
    }

    for (const auto *child : scene.Children(node)) {
        CollectSubtreeControls(scene, *child, controls);
    }
}

void PopupSurfaceController::CollectSubtreeEditors(const Scene &scene, const Scene::Node &node,
                                                   std::vector<PopupTextEditorState> &editors)
{
    const auto kind = node.Content().kind;
    if (kind == Kind::TextField || kind == Kind::TextArea) {
        const auto &editor = node.runtime.editor;
        editors.push_back({node.id, editor.Cursor(), editor.Anchor(), editor.scroll_x,
                           editor.scroll_y, editor.reveal, node.runtime.text_preparation});
    }
    for (const auto *child : scene.Children(node)) {
        CollectSubtreeEditors(scene, *child, editors);
    }
}

bool PopupSurfaceController::PopulatePopupGeometry(const SceneSnapshot &snapshot,
                                                   const Scene::Node &popup,
                                                   contracts::LogicalRect parent_window_geometry,
                                                   PopupSurfaceRequest &request)
{
    const auto &prepared = snapshot.Get(popup.id);
    if (!prepared.popup_placement) {
        return false;
    }
    request.anchor = prepared.popup_placement->effective_anchor;
    const double desired_w = std::ceil(prepared.style.width > 0.0 ? prepared.style.width
                                                                  : prepared.intrinsic_size.width);
    const double desired_h = std::ceil(
        prepared.style.height > 0.0 ? prepared.style.height : prepared.intrinsic_size.height);
    request.desired_body = {desired_w, desired_h};
    const double neck =
        prepared.contour_spec ? contracts::PanelNeckHeight(*prepared.contour_spec) : 0.0;
    request.gap = prepared.style.popup_gap;

    auto align = static_cast<contracts::PopupAnchorAlignment>(prepared.style.popup_anchor_align);
    if (prepared.contour_spec && align == contracts::PopupAnchorAlignment::Center) {
        const double anchor_center = request.anchor.x + request.anchor.width / 2.0;
        const double half_desired = request.desired_body.width / 2.0;
        if (anchor_center < half_desired + 14.0) {
            align = contracts::PopupAnchorAlignment::Start;
        } else if (parent_window_geometry.width - anchor_center < half_desired + 14.0) {
            align = contracts::PopupAnchorAlignment::End;
        }
    }
    request.anchor_alignment = align;

    double effective_neck = 0.0;
    if (prepared.contour_spec && neck > 0.0 &&
        (prepared.popup_placement->side == PopupSide::Below ||
         prepared.popup_placement->side == PopupSide::Above)) {
        double body_x = request.anchor.x;
        if (align == contracts::PopupAnchorAlignment::Center) {
            body_x = request.anchor.x + (request.anchor.width - request.desired_body.width) / 2.0;
        } else if (align == contracts::PopupAnchorAlignment::End) {
            body_x = request.anchor.x + request.anchor.width - request.desired_body.width;
        }
        const double max_x = std::max(parent_window_geometry.x, parent_window_geometry.x +
                                                                    parent_window_geometry.width -
                                                                    request.desired_body.width);
        body_x = std::clamp(body_x, parent_window_geometry.x, max_x);
        const double left = request.anchor.x - body_x;
        if (contracts::PanelAttachmentCenter(request.desired_body, *prepared.contour_spec,
                                             left + request.anchor.width / 2.0, left,
                                             left + request.anchor.width)
                .has_value()) {
            effective_neck = neck;
        }
    }
    request.desired_geometry = {request.desired_body.width,
                                request.desired_body.height + effective_neck};

    switch (prepared.style.popup_placement) {
    case ui::PopupPlacement::Above:
        request.placement_preference = contracts::PopupPlacementPreference::Above;
        break;
    case ui::PopupPlacement::Below:
        request.placement_preference = contracts::PopupPlacementPreference::Below;
        break;
    case ui::PopupPlacement::Left:
        request.placement_preference = contracts::PopupPlacementPreference::Left;
        break;
    case ui::PopupPlacement::Right:
        request.placement_preference = contracts::PopupPlacementPreference::Right;
        break;
    case ui::PopupPlacement::Center:
        request.placement_preference = contracts::PopupPlacementPreference::Center;
        break;
    case ui::PopupPlacement::Auto:
    case ui::PopupPlacement::AtCursor:
        switch (prepared.popup_placement->side) {
        case PopupSide::Above:
            request.placement_preference = contracts::PopupPlacementPreference::Above;
            break;
        case PopupSide::Left:
            request.placement_preference = contracts::PopupPlacementPreference::Left;
            break;
        case PopupSide::Right:
            request.placement_preference = contracts::PopupPlacementPreference::Right;
            break;
        case PopupSide::Center:
            request.placement_preference = contracts::PopupPlacementPreference::Center;
            break;
        case PopupSide::Below:
        case PopupSide::EdgePanel:
            request.placement_preference = contracts::PopupPlacementPreference::Below;
            break;
        }
        break;
    }

    return contracts::PreparePopupPositioner({request.anchor, request.desired_geometry, request.gap,
                                              request.anchor_alignment,
                                              request.placement_preference},
                                             parent_window_geometry)
        .has_value();
}

bool PopupSurfaceController::PopulateDialogGeometry(const SceneSnapshot &snapshot,
                                                    const Scene::Node &popup,
                                                    contracts::LogicalRect parent_window_geometry,
                                                    PopupSurfaceRequest &request)
{
    const auto body = DialogSurfaceBounds(snapshot, popup.id);
    if (!IntegerRect(body) || body.width > parent_window_geometry.width ||
        body.height > parent_window_geometry.height) {
        return false;
    }
    request.anchor = body;
    request.desired_body = {body.width, body.height};
    request.desired_geometry = request.desired_body;
    return true;
}

bool PopupSurfaceController::PopulateGeometry(const SceneSnapshot &snapshot,
                                              const Scene::Node &popup,
                                              contracts::LogicalRect parent_window_geometry,
                                              PopupSurfaceRequest &request)
{
    static_assert(static_cast<std::size_t>(ChildSurfaceKind::Popup) == 0);
    static_assert(static_cast<std::size_t>(ChildSurfaceKind::Dialog) == 1);
    static constexpr std::array<GeometryPopulator, kSurfaceKindCount> kPopulators = {
        &PopupSurfaceController::PopulatePopupGeometry,
        &PopupSurfaceController::PopulateDialogGeometry,
    };
    const auto index = static_cast<std::size_t>(request.kind);
    return index < kPopulators.size() &&
           kPopulators[index](snapshot, popup, parent_window_geometry, request);
}

std::optional<PopupSurfaceRequest> PopupSurfaceController::BuildPreparedRequest(
    const Scene &scene, const std::shared_ptr<const SceneSnapshot> &snapshot,
    const std::shared_ptr<const InputSnapshot> &input, contracts::WindowId window,
    std::uint64_t parent_configure_generation, contracts::LogicalRect parent_window_geometry,
    std::shared_ptr<PopupSurfaceSource> &source_out)
{
    source_out.reset();
    const auto *popup = scene.Find(scene.NativeSurfaceRoot());
    if (!popup || !scene.IsVisible(*popup) || !scene.IsEnabled(*popup) ||
        !parent_configure_generation || !IntegerRect(parent_window_geometry) || !snapshot ||
        !input) {
        return std::nullopt;
    }

    const auto &prepared = snapshot->Get(popup->id);
    if (!prepared.style.visible || prepared.bounds.width <= 0 || prepared.bounds.height <= 0) {
        return std::nullopt;
    }

    const bool dialog = scene.OwnerModalToken() != 0;
    PopupSurfaceRequest request;
    request.kind = dialog ? ChildSurfaceKind::Dialog : ChildSurfaceKind::Popup;
    request.scene = scene.input_scene_id_;
    request.popup_token = scene.NativeSurfaceToken();
    request.active_node = popup->id;
    request.trigger = dialog ? contracts::NodeId{} : popup->runtime.popup_anchor;
    request.parent_configure_generation = parent_configure_generation;
    request.scene_revision = scene.transaction_revision_;
    request.pixels_revision = scene.pixels_revision_;
    request.theme_generation = scene.ThemeGeneration();
    request.requires_backdrop = RequiresBackdrop(*snapshot, popup->id);
    request.parent_window_geometry = parent_window_geometry;
    if (!PopulateGeometry(*snapshot, *popup, parent_window_geometry, request)) {
        return std::nullopt;
    }

    auto source = std::make_shared<PopupSurfaceSource>();
    source->metadata = request;
    source->snapshot = snapshot;
    source->input = input;
    source->window = window;
    CollectSubtreeControls(scene, *popup, source->controls);
    CollectSubtreeEditors(scene, *popup, source->text_editors);
    request.source = source;
    source_out = std::move(source);
    return request;
}

std::optional<PopupSurfacePlan>
PopupSurfaceController::PrepareFromSource(const Scene &scene, const PopupSurfaceRequest &request,
                                          const PopupSurfaceConfigure &configure,
                                          std::string *diagnostic)
{
    if (diagnostic) {
        diagnostic->clear();
    }

    try {
        const auto *popup = scene.Find(scene.NativeSurfaceRoot());
        const auto kind =
            scene.OwnerModalToken() ? ChildSurfaceKind::Dialog : ChildSurfaceKind::Popup;
        if (request.kind != kind || !request.source || !request.source->snapshot ||
            !request.source->input ||
            !scene.CurrentOwnerModalSnapshot(request.source->input.get()) ||
            request.source->metadata != Metadata(request) || !popup ||
            popup->id != request.active_node ||
            (kind == ChildSurfaceKind::Popup && popup->runtime.popup_anchor != request.trigger) ||
            request.scene != scene.input_scene_id_ ||
            request.popup_token != scene.NativeSurfaceToken() || !scene.IsVisible(*popup) ||
            !scene.IsEnabled(*popup) || !configure.parent_configure_generation ||
            (kind == ChildSurfaceKind::Popup &&
             configure.parent_configure_generation != request.parent_configure_generation) ||
            configure.parent_configure_generation > request.parent_configure_generation ||
            !configure.configure_generation || !IntegerRect(configure.window_bounds)) {
            throw std::invalid_argument("Stale or invalid popup surface configure source");
        }

        return PreparePopupSurfaceValues(request, configure, scene.shaper_, scene.font_,
                                         scene.popup_surface_prepared_.get());
    } catch (const std::bad_alloc &) {
        throw;
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return std::nullopt;
    }
}

std::optional<PopupSurfaceRequest>
PopupSurfaceController::CaptureRequest(Scene &scene, std::uint64_t parent_configure_generation,
                                       contracts::LogicalRect parent_window_geometry)
{
    const auto *popup = scene.Find(scene.NativeSurfaceRoot());
    if (!popup || !scene.IsVisible(*popup) || !scene.IsEnabled(*popup) ||
        !parent_configure_generation || !IntegerRect(parent_window_geometry) ||
        !scene.popup_snapshot_ || !scene.input_snapshot_ ||
        scene.popup_snapshot_pixels_revision_ != scene.pixels_revision_ ||
        Has(scene.dirty_, Dirty::Layout) || Has(scene.dirty_, Dirty::Paint)) {
        return std::nullopt;
    }

    if (scene.popup_snapshot_revision_ != scene.transaction_revision_) {
        auto snapshot = scene.CaptureSnapshot(Scene::SnapshotMode::Resolved);
        scene.ApplyScrollVisuals(snapshot);
        scene.ApplySliderVisuals(snapshot);
        auto prepared = std::make_shared<const SceneSnapshot>(std::move(snapshot));
        // Metadata-only packets do not call Build. Sample committed values,
        // including hidden theme styles, without layout or pixel invalidation.
        scene.input_snapshot_dirty_ = true;
        scene.UpdateInputSnapshot();
        scene.popup_snapshot_ = std::move(prepared);
        scene.popup_surface_source_.reset();
        scene.popup_snapshot_revision_ = scene.transaction_revision_;
    } else {
        scene.UpdateInputSnapshot();
    }

    const auto &prepared = scene.popup_snapshot_->Get(popup->id);
    if (prepared.bounds.width <= 0 || prepared.bounds.height <= 0) {
        return std::nullopt;
    }

    const bool dialog = scene.OwnerModalToken() != 0;
    PopupSurfaceRequest request;
    request.kind = dialog ? ChildSurfaceKind::Dialog : ChildSurfaceKind::Popup;
    request.scene = scene.input_scene_id_;
    request.popup_token = scene.NativeSurfaceToken();
    request.active_node = popup->id;
    request.trigger = dialog ? contracts::NodeId{} : popup->runtime.popup_anchor;
    request.parent_configure_generation = parent_configure_generation;
    request.scene_revision = scene.transaction_revision_;
    request.pixels_revision = scene.pixels_revision_;
    request.theme_generation = scene.ThemeGeneration();
    request.requires_backdrop = RequiresBackdrop(*scene.popup_snapshot_, popup->id);
    request.parent_window_geometry = parent_window_geometry;
    if (!PopulateGeometry(*scene.popup_snapshot_, *popup, parent_window_geometry, request)) {
        return std::nullopt;
    }

    scene.popup_parent_configure_generation_ = parent_configure_generation;
    if (scene.popup_surface_source_ && scene.popup_surface_source_->metadata == request &&
        scene.popup_surface_source_->input == scene.input_snapshot_) {
        request.source = scene.popup_surface_source_;
        return request;
    }

    auto source = std::make_shared<PopupSurfaceSource>();
    source->metadata = request;
    source->snapshot = scene.popup_snapshot_;
    source->input = scene.input_snapshot_;
    source->window = scene.popup_snapshot_window_;
    CollectSubtreeControls(scene, *popup, source->controls);
    scene.popup_surface_source_ = std::move(source);
    request.source = scene.popup_surface_source_;
    return request;
}

std::optional<PopupSurfacePlan>
PopupSurfaceController::Prepare(const Scene &scene, const PopupSurfaceRequest &request,
                                const PopupSurfaceConfigure &configure, std::string *diagnostic)
{
    if (diagnostic) {
        diagnostic->clear();
    }

    try {
        const auto *popup = scene.Find(scene.NativeSurfaceRoot());
        const auto kind =
            scene.OwnerModalToken() ? ChildSurfaceKind::Dialog : ChildSurfaceKind::Popup;
        if (request.kind != kind || !request.source ||
            !scene.CurrentOwnerModalSnapshot(request.source->input.get()) ||
            request.source != scene.popup_surface_source_ ||
            request.source->snapshot != scene.popup_snapshot_ ||
            request.source->input != scene.input_snapshot_ ||
            request.source->metadata != Metadata(request) || !popup ||
            popup->id != request.active_node ||
            (kind == ChildSurfaceKind::Popup && popup->runtime.popup_anchor != request.trigger) ||
            request.scene != scene.input_scene_id_ ||
            request.popup_token != scene.NativeSurfaceToken() ||
            request.scene_revision != scene.transaction_revision_ ||
            request.pixels_revision != scene.pixels_revision_ ||
            request.theme_generation != scene.ThemeGeneration() || !scene.IsVisible(*popup) ||
            !scene.IsEnabled(*popup) || Has(scene.dirty_, Dirty::Layout) ||
            Has(scene.dirty_, Dirty::Paint) ||
            request.parent_configure_generation != scene.popup_parent_configure_generation_ ||
            !configure.parent_configure_generation ||
            (kind == ChildSurfaceKind::Popup &&
             configure.parent_configure_generation != request.parent_configure_generation) ||
            configure.parent_configure_generation > request.parent_configure_generation ||
            !configure.configure_generation || !IntegerRect(configure.window_bounds)) {
            throw std::invalid_argument("Stale or invalid popup surface configure source");
        }

        auto plan = PreparePopupSurfaceValues(request, configure, scene.shaper_, scene.font_,
                                              scene.popup_surface_prepared_.get());
        scene.popup_surface_prepared_ = plan.prepared;
        ++scene.popup_surface_preparation_stats_.preparations;
        if (plan.prepared->layout_reused) {
            ++scene.popup_surface_preparation_stats_.layout_reuses;
        } else {
            ++scene.popup_surface_preparation_stats_.layouts;
        }
        return plan;
    } catch (const std::bad_alloc &) {
        throw;
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return std::nullopt;
    }
}

SceneSnapshot Scene::CaptureSnapshot(SnapshotMode mode) const
{
    SceneSnapshot snapshot;
    if (theme_) {
        snapshot.controls = ResolveControlStyle(*theme_);
        snapshot.icon_theme = theme_->icon_theme;
        if (const auto accent = contracts::ThemeColorValue(*theme_, "accent")) {
            snapshot.icon_palette.accent = *accent;
        }
        if (const auto success = contracts::ThemeColorValue(*theme_, "feedbackSuccess")) {
            snapshot.icon_palette.success = *success;
        }
        if (const auto error = contracts::ThemeColorValue(*theme_, "feedbackError")) {
            snapshot.icon_palette.error = *error;
        }
    }
    snapshot.root = root_->id;
    snapshot.nodes.reserve(nodes_.size());
    for (std::size_t index = 0; index < nodes_.size(); ++index) {
        snapshot.nodes.push_back(CaptureSnapshotNode(index, mode));
    }
    ApplyPopupScrollOffsets(snapshot);
    return snapshot;
}

SnapshotNode Scene::CaptureSnapshotNode(std::size_t index, SnapshotMode mode) const
{
    SnapshotNode item;
    const Node *node = nodes_[index];
    if (!node) {
        item.id = {static_cast<std::uint32_t>(index), 0};
        item.style.visible = false;
        return item;
    }
    item.id = node->id;
    item.kind = node->Content().kind;
    item.popup_anchor = node->runtime.popup_anchor;
    item.popup_anchor_rect = node->runtime.popup_anchor_rect;
    item.tooltip_anchor = node->id == active_tooltip_ ? tooltip_anchor_ : contracts::NodeId{};
    item.parent = node->topology.Parent();
    item.style = node->Content().style;
    item.style.visible = IsVisible(*node);
    item.text = node->Content().text;
    item.placeholder = node->Content().placeholder;
    item.icon = node->Content().icon;
    item.stream_id = node->Content().stream_id;
    item.value = node->Content().value;
    item.scroll_offset = node->layout.scroll_offset;
    item.scroll_content_height = node->layout.scroll_content_height;
    item.checked = node->Content().checked;
    item.interaction = State(node->id);
    item.presentation = node->Content().presentation;
    item.image = node->Content().image;
    item.intrinsic_size = (mode == SnapshotMode::Resolved && node->Content().kind != Kind::Image)
                              ? node->layout.measured_size
                              : node->Content().intrinsic_size;
    item.image_ready = node->Content().image_ready;
    item.bounds = node->layout.bounds;
    item.presentation_scope_override = node->Content().presentation_scope_override;
    item.cache_boundary = node->Content().cache_boundary;
    item.contour_source = node->Content().contour_source;
    item.contour = node->Content().contour;
    item.contour_spec = node->Content().contour_spec;
    item.contour_request = node->Content().contour_request;
    item.contour_prepared = node->Content().contour_prepared;
    item.popup_placement = node->Content().popup_placement;
    if (mode == SnapshotMode::Resolved) {
        item.shaped = node->layout.Shape();
    }
    if (mode == SnapshotMode::Resolved &&
        (node->Content().kind == Kind::TextField || node->Content().kind == Kind::TextArea) &&
        popup_snapshot_ && !Has(dirty_, Dirty::Paint) && !Has(dirty_, Dirty::Layout) &&
        node->id.index < popup_snapshot_->nodes.size()) {
        const auto &previous = popup_snapshot_->nodes[node->id.index];
        if (previous.id == node->id && previous.text == node->Content().text &&
            previous.bounds == node->layout.bounds) {
            item.shaped = previous.shaped;
            item.text_selection = previous.text_selection;
            item.text_caret = previous.text_caret;
        }
    }
    item.revision = node->revision;
    ApplyPresentation(*node, item);
    item.children = node->topology.Children();
    return item;
}

std::optional<PopupSurfaceRequest>
Scene::CapturePopupSurfaceRequest(std::uint64_t parent_configure_generation)
{
    return CapturePopupSurfaceRequest(
        parent_configure_generation,
        {0, 0, std::ceil(viewport_.width), std::ceil(viewport_.height)});
}

std::optional<PopupSurfaceRequest>
Scene::CapturePopupSurfaceRequest(std::uint64_t parent_configure_generation,
                                  contracts::LogicalRect parent_window_geometry)
{
    return PopupSurfaceController::CaptureRequest(*this, parent_configure_generation,
                                                  parent_window_geometry);
}

std::optional<PopupSurfacePlan> Scene::PreparePopupSurface(const PopupSurfaceRequest &request,
                                                           const PopupSurfaceConfigure &configure,
                                                           std::string *diagnostic) const
{
    return PopupSurfaceController::Prepare(*this, request, configure, diagnostic);
}

PopupSurfacePreparationStats Scene::GetPopupSurfacePreparationStats() const noexcept
{
    return popup_surface_preparation_stats_;
}
} // namespace prism::runtime
