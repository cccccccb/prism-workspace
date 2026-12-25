#include "surface_effects_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace prism::wm {
namespace {

using effect_detail::AuroraPalette;
using effect_detail::BuildViewRimParams;
using effect_detail::kRimEpsilon;
using effect_detail::kRimHaloExtent;
using effect_detail::ResolveAuroraPalette;

struct PaintGeometry {
    int x{}, y{}, width{}, height{};
    double local_x{}, local_y{};
};

struct EffectTarget {
    wlr_surface *surface{};
    wlr_scene_tree *tree{};
    WlrXdgView *view{};
    contracts::LogicalRect bounds{};
    int parent_x{}, parent_y{};
};

std::optional<PaintGeometry> Geometry(const Region &region, contracts::LogicalRect view,
                                      double decoration_extent)
{
    const double padding = std::ceil(std::max(region.blur_radius, decoration_extent));
    const double left = view.x + region.bounds.x;
    const double top = view.y + region.bounds.y;
    const double right = left + region.bounds.width;
    const double bottom = top + region.bounds.height;
    if (!std::isfinite(padding) || !std::isfinite(left) || !std::isfinite(top) ||
        !std::isfinite(right) || !std::isfinite(bottom) || padding < 0 ||
        region.bounds.width <= 0 || region.bounds.height <= 0) {
        return std::nullopt;
    }

    const double x = std::floor(left) - padding;
    const double y = std::floor(top) - padding;
    const double width = std::ceil(right) - x + padding;
    const double height = std::ceil(bottom) - y + padding;
    constexpr double kOriginLimit = 1e8;
    if (std::abs(x) > kOriginLimit || std::abs(y) > kOriginLimit || width <= 0 || height <= 0 ||
        width > 8192 || height > 8192) {
        return std::nullopt;
    }
    return PaintGeometry{int(x), int(y), int(width), int(height), left - x, top - y};
}

bool RejectEffectInput(wlr_scene_buffer *, double *, double *)
{
    return false;
}

struct SurfaceOrigin {
    wlr_surface *surface{};
    std::optional<contracts::LogicalPoint> point;

    static void Find(wlr_scene_buffer *buffer, int, int, void *data)
    {
        auto &search = *static_cast<SurfaceOrigin *>(data);
        const auto *leaf = wlr_scene_surface_try_from_buffer(buffer);
        int x{};
        int y{};
        if (leaf && leaf->surface == search.surface &&
            wlr_scene_node_coords(&buffer->node, &x, &y)) {
            search.point = contracts::LogicalPoint{double(x), double(y)};
        }
    }
};

std::optional<EffectTarget> PreparePopupTarget(const SurfaceEffects::Target &target)
{
    if (!target.surface || !target.tree || !target.tree->node.parent) {
        return std::nullopt;
    }

    SurfaceOrigin search{target.surface, {}};
    wlr_scene_node_for_each_buffer(&target.tree->node, SurfaceOrigin::Find, &search);
    EffectTarget result{target.surface, target.tree};
    if (!search.point || !wlr_scene_node_coords(&target.tree->node.parent->node, &result.parent_x,
                                                &result.parent_y)) {
        return std::nullopt;
    }
    result.bounds = {search.point->x, search.point->y, double(target.surface->current.width),
                     double(target.surface->current.height)};
    return result;
}

void CollectOrderedTargets(wlr_scene_node *node,
                           const std::map<wlr_scene_node *, EffectTarget> &by_node,
                           std::vector<const EffectTarget *> &ordered)
{
    if (auto it = by_node.find(node); it != by_node.end()) {
        ordered.push_back(&it->second);
    }
    if (node->type != WLR_SCENE_NODE_TREE) {
        return;
    }
    auto *tree = wlr_scene_tree_from_node(node);
    wlr_scene_node *child;
    wl_list_for_each(child, &tree->children, link)
    {
        CollectOrderedTargets(child, by_node, ordered);
    }
}

bool IsFrameRegion(const Region &region, const contracts::ThemeDecoration &style,
                   const contracts::LogicalRect &bounds)
{
    return !region.contour && style.enabled && std::abs(region.bounds.x) < 0.01 &&
           std::abs(region.bounds.y) < 0.01 &&
           std::abs(region.bounds.width - bounds.width) < 0.01 &&
           std::abs(region.bounds.height - bounds.height) < 0.01;
}

std::span<const Region> ResolveTargetRegions(const WlrXdgView *view,
                                             std::span<const Region> committed,
                                             const contracts::ThemeDecoration &style,
                                             const contracts::LogicalRect &bounds,
                                             std::vector<Region> &scratch)
{
    scratch.clear();
    std::span<const Region> regions = committed;
    const double header_offset =
        (view && view->header_height > 0) ? static_cast<double>(view->header_height) : 0.0;
    double lifted_frame_blur = 0.0;

    if (header_offset > 0.0 && !regions.empty()) {
        scratch.reserve(regions.size() + 1U);
        const double client_h = std::max(1.0, static_cast<double>(view->height) - header_offset);
        for (auto region : regions) {
            if (!region.contour && region.blur_radius > 0.0 && std::abs(region.bounds.x) < 1.5 &&
                std::abs(region.bounds.y) < 1.5 &&
                std::abs(region.bounds.width - static_cast<double>(view->width)) < 2.5 &&
                std::abs(region.bounds.height - client_h) < 2.5) {
                lifted_frame_blur = std::max(lifted_frame_blur, region.blur_radius);
                continue;
            }
            if (region.contour) {
                for (auto &point : region.contour->points) {
                    point.y += header_offset;
                }
                region.bounds = contracts::ContourBounds(*region.contour);
            } else {
                region.bounds.y += header_offset;
            }
            scratch.push_back(std::move(region));
        }
        regions = scratch;
    }

    if (view && view->presentation) {
        if (scratch.empty()) {
            scratch.assign(regions.begin(), regions.end());
        }
        const auto &source = view->presentation->source;
        const double scale_x = bounds.width / source.width;
        const double scale_y = bounds.height / source.height;
        for (auto &region : scratch) {
            if (region.contour) {
                for (auto &point : region.contour->points) {
                    point.x = (point.x - source.x) * scale_x;
                    point.y = (point.y - source.y) * scale_y;
                }
                region.bounds = contracts::ContourBounds(*region.contour);
            } else {
                region.bounds = {(region.bounds.x - source.x) * scale_x,
                                 (region.bounds.y - source.y) * scale_y,
                                 region.bounds.width * scale_x, region.bounds.height * scale_y};
            }
            region.corner_radius *= std::min(scale_x, scale_y);
        }
        regions = scratch;
    }

    if (style.enabled) {
        bool has_frame = false;
        for (std::size_t i = 0; i < regions.size(); ++i) {
            if (IsFrameRegion(regions[i], style, bounds)) {
                has_frame = true;
                if (lifted_frame_blur > 0.0 && !scratch.empty()) {
                    scratch[i].blur_radius = std::max(scratch[i].blur_radius, lifted_frame_blur);
                }
                break;
            }
        }
        if (!has_frame) {
            if (scratch.empty()) {
                scratch.assign(regions.begin(), regions.end());
            }
            scratch.insert(scratch.begin(),
                           {{0, 0, bounds.width, bounds.height}, style.radius, lifted_frame_blur});
            regions = scratch;
        }
    }
    return regions;
}

void HashRegionInputs(Walk &walk, const Region &region, const PaintGeometry &geometry,
                      bool decoration, const contracts::ThemeDecoration &style,
                      const PrismRimParams &rim, std::uint64_t &backdrop_hash)
{
    walk.Value(region.bounds.x);
    walk.Value(region.bounds.y);
    walk.Value(region.bounds.width);
    walk.Value(region.bounds.height);
    walk.Value(bool(region.contour));
    if (region.contour) {
        walk.Value(region.contour->points.size());
        for (auto point : region.contour->points) {
            walk.Value(point.x);
            walk.Value(point.y);
        }
    }
    walk.Value(geometry.local_x);
    walk.Value(geometry.local_y);
    walk.Hash(&region.corner_radius, sizeof(region.corner_radius));
    walk.Hash(&region.blur_radius, sizeof(region.blur_radius));
    walk.Hash(&decoration, sizeof(decoration));

    if (decoration) {
        walk.Hash(&style.enabled, sizeof(style.enabled));
        walk.Hash(&style.radius, sizeof(style.radius));
        walk.Hash(&style.border_width, sizeof(style.border_width));
        walk.Hash(&style.border, sizeof(style.border));
        walk.Hash(&style.shadow_blur, sizeof(style.shadow_blur));
        walk.Hash(&style.shadow_y, sizeof(style.shadow_y));
        walk.Hash(&style.shadow, sizeof(style.shadow));
    }

    walk.Hash(&geometry.x, sizeof(geometry.x));
    walk.Hash(&geometry.y, sizeof(geometry.y));
    backdrop_hash = walk.hash;

    if (decoration && rim.intensity > kRimEpsilon) {
        const int q_intensity = static_cast<int>(std::lround(rim.intensity * 1000.0f));
        const int q_phase = static_cast<int>(std::lround(rim.phase * 1000.0f));
        walk.Hash(&q_intensity, sizeof(q_intensity));
        walk.Hash(&q_phase, sizeof(q_phase));
        walk.Hash(&rim.c0, sizeof(rim.c0));
        walk.Hash(&rim.c1, sizeof(rim.c1));
        walk.Hash(&rim.c2, sizeof(rim.c2));
        walk.Hash(&rim.c3, sizeof(rim.c3));
    }
}

void CommitPaintBuffer(Paint &paint, const LogicalRect &damage, int x, int y, int w, int h,
                       bool full)
{
    if (full) {
        wlr_scene_buffer_set_buffer(paint.node, paint.result->buffer);
        return;
    }

    const int left = std::clamp(int(std::floor(damage.x - x)), 0, w);
    const int top = std::clamp(int(std::floor(damage.y - y)), 0, h);
    const int right = std::clamp(int(std::ceil(damage.x + damage.width - x)), left, w);
    const int bottom = std::clamp(int(std::ceil(damage.y + damage.height - y)), top, h);
    pixman_region32_t local;
    pixman_region32_init_rect(&local, left, top, right - left, bottom - top);
    wlr_scene_buffer_set_buffer_with_damage(paint.node, paint.result->buffer, &local);
    pixman_region32_fini(&local);
}

} // namespace

void SurfaceEffects::Impl::FailPaint(Paint &paint, UpdateResult &result)
{
    ++counters.failed_regions;
    paint.valid = false;
    paint.had_rim = false;
    if (paint.tree && paint.tree->node.enabled) {
        wlr_scene_node_set_enabled(&paint.tree->node, false);
        result.scene_changed = true;
    }
}

bool SurfaceEffects::Impl::CaptureAndBlurBackdrop(Paint &paint, const Region &,
                                                  const effects::KawaseParams &params,
                                                  wlr_scene *scene, wlr_scene_node *target_node,
                                                  const std::set<wlr_scene_node *> &own,
                                                  const LogicalRect &footprint, int x, int y,
                                                  const std::optional<effects::RepaintPlan> &repair)
{
    ++counters.capture_pass_attempts;
    auto &base = *paint.mip_chain[0];
    auto *pass = wlr_renderer_begin_buffer_pass(renderer, base.buffer, nullptr);
    if (!pass) {
        PRISM_LOG_ERROR("SURFACE-EFFECT", "Capture pass failed");
        return false;
    }

    wlr_render_rect_options clear{};
    clear.box = {0, 0, base.buffer->width, base.buffer->height};
    clear.blend_mode = WLR_RENDER_BLEND_MODE_NONE;
    const effects::PixelRegion capture_area =
        repair ? repair->capture
               : effects::PixelRegion{0, 0, base.buffer->width, base.buffer->height};

    glEnable(GL_SCISSOR_TEST);
    glScissor(capture_area.x, capture_area.y, capture_area.width, capture_area.height);
    wlr_render_pass_add_rect(pass, &clear);
    Walk capture{target_node, &paint.tree->node, renderer, pass, double(x), double(y), 0.5};
    capture.excluded = &own;
    capture.footprint = footprint;
    capture.counters = &counters;
    capture.Node(&scene->tree.node);
    glDisable(GL_SCISSOR_TEST);

    const bool submitted = wlr_render_pass_submit(pass);
    const bool captured = submitted && !capture.capture_failed;
    if (captured) {
        ++counters.capture_passes;
        counters.capture_pixels += capture_area.Area();
    }
    if (!captured) {
        PRISM_LOG_ERROR("SURFACE-EFFECT", "Capture submission failed");
        return false;
    }

    const int levels = params.levels;
    for (int lvl = 0; lvl < levels; ++lvl) {
        const effects::PixelRegion *clip =
            repair ? &repair->down[static_cast<std::size_t>(lvl)] : nullptr;
        if (!KawasePass(*paint.mip_chain[static_cast<std::size_t>(lvl + 1)],
                        *paint.mip_chain[static_cast<std::size_t>(lvl)], kawase_down,
                        kawase_down_uniforms, params.offset, clip)) {
            PRISM_LOG_ERROR("SURFACE-EFFECT", "Dual-Kawase downsample pass %d failed", lvl);
            return false;
        }
    }

    for (int lvl = levels - 1; lvl >= 0; --lvl) {
        const effects::PixelRegion *clip =
            repair ? &repair->up[static_cast<std::size_t>(lvl)] : nullptr;
        if (!KawasePass(*paint.mip_chain[static_cast<std::size_t>(lvl)],
                        *paint.mip_chain[static_cast<std::size_t>(lvl + 1)], kawase_up,
                        kawase_up_uniforms, params.offset, clip)) {
            PRISM_LOG_ERROR("SURFACE-EFFECT", "Dual-Kawase upsample pass %d failed", lvl);
            return false;
        }
    }
    return true;
}

bool SurfaceEffects::Impl::EnsurePaintBuffers(Paint &paint, int w, int h, int kawase_levels)
{
    if (paint.width != w || paint.height != h) {
        for (auto &mip : paint.mip_chain) {
            mip.reset();
        }
        paint.mip_levels = 0;
        paint.result.reset();
        paint.width = w;
        paint.height = h;
    }

    if (kawase_levels <= 0) {
        for (auto &mip : paint.mip_chain) {
            mip.reset();
        }
        paint.mip_levels = 0;
    } else {
        const int half_w = (w + 1) / 2;
        const int half_h = (h + 1) / 2;
        for (int lvl = 0; lvl <= kawase_levels; ++lvl) {
            auto &slot = paint.mip_chain[static_cast<std::size_t>(lvl)];
            if (!slot) {
                const auto [mw, mh] = effects::KawaseMipSize(half_w, half_h, lvl);
                slot = Allocate(mw, mh);
                if (!slot) {
                    PRISM_LOG_ERROR("SURFACE-EFFECT", "Mip buffer allocation failed at level %d",
                                    lvl);
                    return false;
                }
            }
        }
        for (std::size_t lvl = static_cast<std::size_t>(kawase_levels) + 1;
             lvl < paint.mip_chain.size(); ++lvl) {
            paint.mip_chain[lvl].reset();
        }
        paint.mip_levels = kawase_levels;
    }

    if (!paint.result) {
        paint.result = Allocate(w, h);
    }
    if (!paint.result) {
        PRISM_LOG_ERROR("SURFACE-EFFECT", "Result buffer allocation failed");
        return false;
    }
    return true;
}

void SurfaceEffects::Impl::SyncTargetPaints(wlr_surface *surface, wlr_scene_node *target_node,
                                            std::size_t region_count,
                                            std::map<wlr_scene_buffer *, Paint *> &paint_contents,
                                            std::set<wlr_scene_node *> &own, UpdateResult &result)
{
    auto &list = paints[surface];
    while (list.size() > region_count) {
        paint_contents.erase(list.back()->node);
        list.pop_back();
        ++counters.removed_regions;
        result.scene_changed = true;
    }
    while (list.size() < region_count) {
        list.push_back(std::make_unique<Paint>());
        list.back()->identity = ++next_surface_identity;
    }

    for (auto &paint : list) {
        if (paint->tree) {
            continue;
        }
        paint->tree = wlr_scene_tree_create(target_node->parent);
        if (!paint->tree) {
            throw std::bad_alloc();
        }
        wl_signal_add(&paint->tree->node.events.destroy, &paint->tree_destroy.listener);
        paint->node = wlr_scene_buffer_create(paint->tree, nullptr);
        if (!paint->node) {
            throw std::bad_alloc();
        }
        paint->node->point_accepts_input = RejectEffectInput;
        result.scene_changed = true;
    }

    auto *successor = target_node;
    for (auto it = list.rbegin(); it != list.rend(); ++it) {
        auto *node = &(*it)->tree->node;
        if (node->link.next != &successor->link) {
            wlr_scene_node_place_below(node, successor);
            ++counters.scene_reorders;
            result.scene_changed = true;
        }
        successor = node;
    }

    own.clear();
    for (const auto &paint : list) {
        if (paint->tree) {
            own.insert(&paint->tree->node);
        }
    }
}

void SurfaceEffects::Impl::UpdateTargetRegion(
    Paint &p, const Region &source_region, wlr_scene *scene, wlr_scene_node *target_node,
    int parent_x, int parent_y, const contracts::LogicalRect &bounds,
    const contracts::ThemeDecoration &style, const PrismRimParams &rim,
    const std::set<wlr_scene_node *> &own, std::map<wlr_scene_buffer *, Paint *> &paint_contents,
    UpdateResult &result)
{
    ++counters.regions_checked;
    const bool decoration = IsFrameRegion(source_region, style, bounds);
    Region frame;
    if (decoration) {
        frame = source_region;
        frame.corner_radius = style.radius;
    }
    const auto &r = decoration ? frame : source_region;

    const bool want_rim = decoration && rim.intensity > kRimEpsilon;
    const double rim_extent = want_rim ? kRimHaloExtent : 0.0;
    const double decoration_extent =
        decoration ? std::max({style.border_width, style.shadow_blur + std::abs(style.shadow_y),
                               rim_extent})
                   : 0.0;
    const auto geometry = Geometry(r, bounds, decoration_extent);
    if (!geometry) {
        ++counters.invalid_regions;
        FailPaint(p, result);
        return;
    }
    if (!p.tree->node.enabled) {
        wlr_scene_node_set_enabled(&p.tree->node, true);
        result.scene_changed = true;
    }

    const int x = geometry->x;
    const int y = geometry->y;
    const int w = geometry->width;
    const int h = geometry->height;
    if (p.tree->node.x != x - parent_x || p.tree->node.y != y - parent_y) {
        wlr_scene_node_set_position(&p.tree->node, x - parent_x, y - parent_y);
        result.scene_changed = true;
    }

    Walk walk{target_node, &p.tree->node, renderer};
    walk.excluded = &own;
    walk.paint_contents = &paint_contents;
    walk.footprint = effects::CaptureFootprint(x, y, w, h);
    walk.contents = &contents;
    walk.previous = &p.dependencies;
    walk.counters = &counters;
    if (r.blur_radius > 0) {
        walk.Node(&scene->tree.node);
    }

    std::uint64_t backdrop_hash = 0;
    HashRegionInputs(walk, r, *geometry, decoration, style, rim, backdrop_hash);
    if (p.valid && !walk.dependency_changed && p.key == walk.hash && p.width == w &&
        p.height == h) {
        ++counters.cache_hits;
        if (walk.advanced_without_damage) {
            ++counters.partial_damage_cache_hits;
        }
        p.dependencies = std::move(walk.candidates);
        return;
    }

    ++counters.cache_misses;
    const LogicalRect output_bounds{double(x), double(y), double(w), double(h)};
    const effects::KawaseParams kawase =
        effects::ComputeKawaseParams(r.blur_radius, (w + 1) / 2, (h + 1) / 2);
    const bool backdrop = kawase.levels > 0;
    const bool has_mips = backdrop && p.mip_levels == kawase.levels && p.mip_chain[0] != nullptr;
    const bool reuse_backdrop = p.valid && !walk.dependency_changed &&
                                p.backdrop_key == backdrop_hash && p.width == w && p.height == h &&
                                (!backdrop || has_mips);
    const bool full = reuse_backdrop || !p.valid || !p.result || (backdrop && !has_mips) ||
                      walk.full_damage || p.structure_key != walk.structure_hash ||
                      p.bounds != output_bounds || effects::IsEmpty(walk.damage);
    const auto damage = effects::MaterialDamage(walk.damage, output_bounds, r.blur_radius);
    const auto repair =
        full ? std::nullopt : effects::PlanRepaint(damage, output_bounds, r.blur_radius);

    if (!PrepareMask(p, r, w, h, geometry->local_x, geometry->local_y)) {
        FailPaint(p, result);
        return;
    }

    if (!EnsurePaintBuffers(p, w, h, kawase.levels)) {
        FailPaint(p, result);
        return;
    }
    if (backdrop && !reuse_backdrop &&
        !CaptureAndBlurBackdrop(p, r, kawase, scene, target_node, own, walk.footprint, x, y,
                                repair)) {
        FailPaint(p, result);
        return;
    }
    const std::array<effects::PixelRegion, 1> single_repair = {repair ? repair->material
                                                                      : effects::PixelRegion{}};
    const std::span<const effects::PixelRegion> repair_span =
        repair ? std::span<const effects::PixelRegion>(single_repair)
               : std::span<const effects::PixelRegion>{};
    if (!Draw(*p.result, p.mip_chain[0].get(), backdrop ? material : decoration_material, w, h, &r,
              geometry->local_x, geometry->local_y, decoration ? &style : nullptr, &p, repair_span,
              want_rim ? &rim : nullptr)) {
        PRISM_LOG_ERROR("SURFACE-EFFECT", "Material pass failed");
        FailPaint(p, result);
        return;
    }

    CommitPaintBuffer(p, damage, x, y, w, h, full);
    const std::array damages{damage};
    p.history.Record(damages, 0, full);
    p.bounds = output_bounds;
    p.structure_key = walk.structure_hash;
    p.backdrop_key = backdrop_hash;
    p.key = walk.hash;
    p.had_rim = want_rim;
    p.last_is_decoration = decoration;
    p.last_style = style;
    p.last_region = r;
    p.last_local_x = geometry->local_x;
    p.last_local_y = geometry->local_y;
    p.valid = true;
    p.dependencies = std::move(walk.candidates);
    p.generation = ++generated;
    paint_contents[p.node] = &p;
    counters.partial_regions += repair.has_value();
    ++counters.rendered_regions;
    counters.rendered_pixels += std::uint64_t(w) * std::uint64_t(h);
    result.scene_changed = true;
}

SurfaceEffects::UpdateResult SurfaceEffects::Impl::Update(wlr_scene *scene,
                                                          std::span<WlrXdgView *const> views,
                                                          WlrXdgView *focused,
                                                          const contracts::ThemeSnapshot *theme,
                                                          std::span<const Target> popups)
{
    ++counters.update_calls;
    if (!needs_update && !rim_only_dirty) {
        ++counters.skipped_updates;
        return {};
    }

    const bool full_dirty = needs_update;
    needs_update = false;
    rim_only_dirty = false;
    if (!supported) {
        ++counters.unsupported_updates;
        return {};
    }

    if (!full_dirty) {
        if (auto fast = UpdateRimOnlyFastPath(views, theme)) {
            return *fast;
        }
    }

    UpdateResult result{true, false};
    const AuroraPalette aurora = ResolveAuroraPalette(theme);

    std::set<wlr_surface *> alive;
    std::map<wlr_scene_node *, EffectTarget> by_node;
    for (auto *view : views) {
        if (view->mapped && view->visible) {
            alive.insert(view->toplevel->base->surface);
            by_node.emplace(&view->scene_tree->node,
                            EffectTarget{view->toplevel->base->surface, view->scene_tree, view});
        }
    }
    for (const auto &popup : popups) {
        if (auto target = PreparePopupTarget(popup)) {
            alive.insert(target->surface);
            by_node.emplace(&target->tree->node, *target);
        }
    }

    for (auto it = paints.begin(); it != paints.end();) {
        if (!alive.contains(it->first)) {
            counters.removed_regions += it->second.size();
            result.scene_changed |= !it->second.empty();
            it = paints.erase(it);
        } else {
            ++it;
        }
    }

    std::map<wlr_scene_buffer *, Paint *> paint_contents;
    for (const auto &[surface, list] : paints) {
        for (const auto &paint : list) {
            if (paint->node) {
                paint_contents[paint->node] = paint.get();
            }
        }
    }

    std::vector<const EffectTarget *> ordered;
    ordered.reserve(by_node.size());
    CollectOrderedTargets(&scene->tree.node, by_node, ordered);

    std::vector<Region> prepared_regions;
    std::set<wlr_scene_node *> own;

    for (const auto *target : ordered) {
        auto *view = target->view;
        auto *surface = target->surface;
        const auto state = ResolveDecoration(theme, view && view == focused,
                                             view && view->fullscreen, !view || view->no_focus);
        auto style = view && view->presentation ? view->presentation->decoration : state.style;
        if (!view) {
            style.enabled = false;
        }
        const auto bounds = !view ? target->bounds
                            : view->presentation
                                ? view->presentation->bounds
                                : contracts::LogicalRect{double(view->x), double(view->y),
                                                         double(view->width), double(view->height)};

        std::span<const Region> committed;
        if (auto it = states.find(surface); it != states.end()) {
            committed = it->second->current;
        }
        const auto regions = ResolveTargetRegions(view, committed, style, bounds, prepared_regions);

        SyncTargetPaints(surface, &target->tree->node, regions.size(), paint_contents, own, result);
        const PrismRimParams rim = BuildViewRimParams(view, aurora);
        auto &list = paints[surface];
        for (std::size_t i = 0; i < regions.size(); ++i) {
            UpdateTargetRegion(*list[i], regions[i], scene, &target->tree->node, target->parent_x,
                               target->parent_y, bounds, style, rim, own, paint_contents, result);
        }
    }
    return result;
}

} // namespace prism::wm
