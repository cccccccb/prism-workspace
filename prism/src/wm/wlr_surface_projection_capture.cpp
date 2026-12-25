#include "wlr_surface_projection_p.hpp"

namespace prism::wm::projection_detail {

bool Capture::Enabled(wlr_scene_node *node) const
{
    const auto saved = std::find_if(logical.begin(), logical.end(),
                                    [node](const auto &entry) { return entry.node == node; });
    return saved == logical.end() ? node->enabled : saved->enabled;
}

float Capture::Opacity(wlr_scene_buffer *buffer) const
{
    const auto saved = std::find_if(logical.begin(), logical.end(), [buffer](const auto &entry) {
        return entry.node == &buffer->node;
    });
    return saved == logical.end() ? buffer->opacity : saved->opacity;
}

bool Capture::Visit(wlr_scene_node *node, int x, int y, bool root)
{
    if (++nodes > 512) {
        return false;
    }
    if (!root && !Enabled(node)) {
        return true;
    }
    x += node->x;
    y += node->y;
    if (node->type != WLR_SCENE_NODE_TREE) {
        return Add(node, x, y);
    }

    wlr_scene_node *child;
    wl_list_for_each(child, &wlr_scene_tree_from_node(node)->children, link)
    {
        if (!Visit(child, x, y)) {
            return false;
        }
    }
    return true;
}

bool Capture::Add(wlr_scene_node *node, int x, int y)
{
    if (leaves.size() >= 256) {
        return false;
    }
    auto leaf = std::make_unique<Leaf>();
    leaf->node = node;
    if (node->type == WLR_SCENE_NODE_RECT) {
        const auto *rectangle = wlr_scene_rect_from_node(node);
        leaf->rectangle = true;
        leaf->box = {x, y, rectangle->width, rectangle->height};
        std::copy_n(rectangle->color, 4, leaf->color.begin());
    } else if (node->type == WLR_SCENE_NODE_BUFFER) {
        auto *buffer = wlr_scene_buffer_from_node(node);
        auto *surface = wlr_scene_surface_try_from_buffer(buffer);
        auto *source = buffer->buffer;
        if (!source && surface && surface->surface->buffer) {
            source = &surface->surface->buffer->base;
        }
        if (!source && !buffer->texture) {
            return buffer->texture == nullptr;
        }

        leaf->buffer = source ? wlr_buffer_lock(source) : nullptr;
        leaf->texture = buffer->texture;
        if (!leaf->texture && source) {
            if (auto *client = wlr_client_buffer_get(source)) {
                leaf->texture = client->texture;
            }
        }
        if (!leaf->texture && source) {
            leaf->texture = wlr_texture_from_buffer(renderer, source);
            leaf->owned_texture = true;
        }
        if (!leaf->texture || !wlr_texture_is_gles2(leaf->texture)) {
            return false;
        }

        int width = leaf->texture->width;
        int height = leaf->texture->height;
        wlr_output_transform_coords(buffer->transform, &width, &height);
        leaf->box = {x, y, buffer->dst_width ? buffer->dst_width : width,
                     buffer->dst_height ? buffer->dst_height : height};
        leaf->source = buffer->src_box;
        leaf->transform = wlr_output_transform_invert(buffer->transform);
        leaf->filter = buffer->filter_mode;
        leaf->opacity = Opacity(buffer);
        leaf->surface = surface ? surface->surface : nullptr;
    } else {
        return false;
    }
    const auto &box = leaf->box;
    if (!Bounded({double(box.x), double(box.y), double(box.width), double(box.height)})) {
        return false;
    }

    if (leaves.empty()) {
        bounds = {double(box.x), double(box.y), double(box.width), double(box.height)};
    } else {
        const auto right = std::max(bounds.x + bounds.width, double(box.x) + box.width);
        const auto bottom = std::max(bounds.y + bounds.height, double(box.y) + box.height);
        bounds.x = std::min(bounds.x, double(box.x));
        bounds.y = std::min(bounds.y, double(box.y));
        bounds.width = right - bounds.x;
        bounds.height = bottom - bounds.y;
    }
    leaves.push_back(std::move(leaf));
    return Bounded(bounds);
}

} // namespace prism::wm::projection_detail

namespace prism::wm {

bool SurfaceProjection::Impl::Capture(SurfaceEffects *effects)
{
    auto *target_surface = TargetSurface();
    auto *target_tree = TargetTree();
    auto *target_xdg = TargetXdgSurface();
    if (!target_surface || !target_tree || !target_xdg || !target_surface->buffer) {
        return false;
    }

    std::vector<std::unique_ptr<Node>> next_hidden;
    std::vector<wlr_scene_node *> roots;
    if (effects) {
        roots = effects->PresentationNodes(target_surface);
    }
    roots.push_back(&target_tree->node);
    projection_detail::Capture capture;
    capture.renderer = renderer;
    if (!native_restored) {
        for (const auto &entry : hidden) {
            if (entry->node && entry->kind != Node::Kind::Watch) {
                capture.logical.push_back(
                    {entry->node,
                     entry->kind == Node::Kind::Hidden ? entry->enabled : entry->node->enabled,
                     entry->opacity});
            }
        }
    }
    for (auto *root : roots) {
        if (!capture.Enabled(root)) {
            continue;
        }
        int x{}, y{};
        if (root->parent) {
            projection_detail::GlobalPosition(&root->parent->node, x, y);
        }
        const auto first_leaf = capture.leaves.size();
        if (!capture.Visit(root, x, y, true)) {
            return false;
        }
        const bool client_tree = root == &target_tree->node;
        auto watched = std::make_unique<Node>(this, root,
                                              client_tree ? Node::Kind::Watch : Node::Kind::Hidden);
        watched->enabled = capture.Enabled(root);
        next_hidden.push_back(std::move(watched));
        if (client_tree) {
            for (auto i = first_leaf; i < capture.leaves.size(); ++i) {
                auto *node = capture.leaves[i]->node;
                const auto kind = node->type == WLR_SCENE_NODE_BUFFER ? Node::Kind::Transparent
                                                                      : Node::Kind::Hidden;
                auto saved = std::make_unique<Node>(this, node, kind);
                saved->enabled = capture.Enabled(node);
                saved->opacity = capture.leaves[i]->opacity;
                next_hidden.push_back(std::move(saved));
            }
        }
    }
    if (capture.leaves.empty() || !projection_detail::Bounded(capture.bounds) ||
        !GroupIfChanged(capture, effects)) {
        return false;
    }

    // A live leaf can be reparented out of this presentation without destruction.
    // Release our visibility ownership before dropping its listener/state.
    if (!native_restored) {
        for (const auto &entry : hidden) {
            if (!entry->node ||
                std::any_of(next_hidden.begin(), next_hidden.end(),
                            [&entry](const auto &next) { return next->node == entry->node; })) {
                continue;
            }
            if (entry->kind == Node::Kind::Transparent) {
                wlr_scene_buffer_set_opacity(wlr_scene_buffer_from_node(entry->node),
                                             entry->opacity);
            } else if (entry->kind == Node::Kind::Hidden) {
                wlr_scene_node_set_enabled(entry->node, entry->enabled);
            }
        }
    }
    hidden.swap(next_hidden);
    Observe(capture);
    source_bounds = capture.bounds;
    wlr_box geometry{};
    wlr_xdg_surface_get_geometry(target_xdg, &geometry);
    source_geometry = {double(geometry.x), double(geometry.y), double(geometry.width),
                       double(geometry.height)};
    return true;
}

bool SurfaceProjection::Impl::GroupIfChanged(projection_detail::Capture &capture,
                                             SurfaceEffects *effects)
{
    pending_content_keys.clear();
    bool cacheable = true;
    for (const auto &entry : capture.leaves) {
        const auto &leaf = *entry;
        projection_detail::ContentKey key;
        key.node = leaf.node;
        key.buffer = leaf.buffer;
        key.surface = leaf.surface;
        key.rectangle = leaf.rectangle;
        key.geometry = {double(leaf.box.x),      double(leaf.box.y), double(leaf.box.width),
                        double(leaf.box.height), leaf.source.x,      leaf.source.y,
                        leaf.source.width,       leaf.source.height, leaf.opacity};
        key.color = leaf.color;
        key.transform = leaf.transform;
        key.filter = leaf.filter;
        if (!leaf.rectangle && !leaf.surface) {
            key.material_revision = effects ? effects->PresentationRevision(leaf.node) : 0;
            cacheable &= key.material_revision != 0;
        }
        pending_content_keys.push_back(key);
    }
    if (cacheable && !content_dirty && source && source_bounds == capture.bounds &&
        std::abs(source_scale - render_scale) < 1e-4 && content_keys == pending_content_keys) {
        ++counters.group_cache_hits;
        return true;
    }
    if (!Group(capture)) {
        content_dirty = true;
        return false;
    }
    content_keys.swap(pending_content_keys);
    content_dirty = !cacheable;
    return true;
}

bool SurfaceProjection::Impl::Group(projection_detail::Capture &capture)
{
    const int phys_w = std::max(1, int(std::lround(capture.bounds.width * render_scale)));
    const int phys_h = std::max(1, int(std::lround(capture.bounds.height * render_scale)));
    auto group = Allocate(phys_w, phys_h);
    if (!group) {
        return false;
    }

    projection_detail::ContextScope context(renderer);
    if (!context.IsCurrent()) {
        return false;
    }
    ++counters.group_pass_attempts;
    auto *pass = wlr_renderer_begin_buffer_pass(renderer, group->buffer, nullptr);
    if (!pass) {
        return false;
    }
    wlr_render_rect_options clear{};
    clear.box = {0, 0, phys_w, phys_h};
    clear.blend_mode = WLR_RENDER_BLEND_MODE_NONE;
    wlr_render_pass_add_rect(pass, &clear);
    for (const auto &leaf : capture.leaves) {
        const double lx = (double(leaf->box.x) - capture.bounds.x) * render_scale;
        const double ly = (double(leaf->box.y) - capture.bounds.y) * render_scale;
        const double lr = (double(leaf->box.x + leaf->box.width) - capture.bounds.x) * render_scale;
        const double lb =
            (double(leaf->box.y + leaf->box.height) - capture.bounds.y) * render_scale;
        const int bx = int(std::lround(lx));
        const int by = int(std::lround(ly));
        const wlr_box box{bx, by, std::max(1, int(std::lround(lr)) - bx),
                          std::max(1, int(std::lround(lb)) - by)};
        if (leaf->rectangle) {
            wlr_render_rect_options options{};
            options.box = box;
            options.color = {leaf->color[0], leaf->color[1], leaf->color[2], leaf->color[3]};
            wlr_render_pass_add_rect(pass, &options);
        } else {
            // wlroots normalizes both 2D and external GLES textures into this group.
            wlr_render_texture_options options{};
            options.texture = leaf->texture;
            options.src_box = leaf->source;
            options.dst_box = box;
            options.transform = leaf->transform;
            options.filter_mode = leaf->filter;
            options.alpha = &leaf->opacity;
            wlr_render_pass_add_texture(pass, &options);
        }
    }
    if (!wlr_render_pass_submit(pass)) {
        return false;
    }
    ++counters.group_passes;
    counters.group_pixels += std::uint64_t(phys_w) * std::uint64_t(phys_h);
    counters.source_leaves += capture.leaves.size();
    group->texture = wlr_texture_from_buffer(renderer, group->buffer);
    if (!group->texture) {
        return false;
    }

    group_pool.Submitted(group->buffer);
    source = std::move(group);
    source_scale = render_scale;
    return true;
}

void SurfaceProjection::Impl::Observe(const projection_detail::Capture &capture)
{
    std::erase_if(surfaces, [&capture](const auto &entry) {
        return !entry->surface ||
               std::none_of(capture.leaves.begin(), capture.leaves.end(),
                            [&entry](const auto &leaf) { return leaf->surface == entry->surface; });
    });
    for (const auto &leaf : capture.leaves) {
        if (leaf->surface &&
            std::none_of(surfaces.begin(), surfaces.end(),
                         [&leaf](const auto &entry) { return entry->surface == leaf->surface; })) {
            surfaces.push_back(std::make_unique<Surface>(this, leaf->surface));
        }
    }
}

void SurfaceProjection::Impl::Restore()
{
    if (native_restored) {
        return;
    }

    if (proxy) {
        wlr_scene_node_set_enabled(&proxy->node, false);
    }
    for (const auto &entry : hidden) {
        if (entry->node) {
            if (entry->kind == Node::Kind::Transparent) {
                wlr_scene_buffer_set_opacity(wlr_scene_buffer_from_node(entry->node),
                                             entry->opacity);
            } else if (entry->kind == Node::Kind::Hidden) {
                wlr_scene_node_set_enabled(entry->node, entry->enabled);
            }
        }
    }
    native_restored = true;
}

void SurfaceProjection::Impl::Hide()
{
    if (view && view->scene_tree->node.parent == proxy->node.parent) {
        wlr_scene_node_place_above(&proxy->node, &view->scene_tree->node);
    }
    for (const auto &entry : hidden) {
        if (entry->node) {
            if (entry->kind == Node::Kind::Transparent) {
                // Keep client leaves enabled so native output membership survives.
                wlr_scene_buffer_set_opacity(wlr_scene_buffer_from_node(entry->node), 0);
            } else if (entry->kind == Node::Kind::Hidden) {
                wlr_scene_node_set_enabled(entry->node, false);
            }
        }
    }
    wlr_scene_node_set_enabled(&proxy->node, true);
    native_restored = false;
}

} // namespace prism::wm
