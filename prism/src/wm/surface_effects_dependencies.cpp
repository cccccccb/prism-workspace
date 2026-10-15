#include "surface_effects_internal.hpp"

namespace prism::wm::effect_detail {
void Walk::ObserveDependency(wlr_scene_buffer *buffer, const effects::DamageHistory &history,
                             std::uint64_t identity, std::uint64_t epoch, const LogicalRect &query,
                             const LogicalRect &source, const LogicalRect &destination,
                             bool precise)
{
    effects::DependencyStamp old;
    if (previous) {
        if (auto it = previous->find(buffer); it != previous->end()) {
            old = it->second;
        }
    }
    const auto observed = effects::Observe(history, old, identity, query, epoch);
    candidates[buffer] = observed.stamp;
    Value(identity);
    Value(epoch);
    const auto structural = structure_hash;
    Value(observed.stamp.sampled_revision);
    structure_hash = structural;
    dependency_changed |= observed.changed;
    advanced_without_damage |= observed.advanced_without_damage;
    if (observed.fallback && counters) {
        ++counters->damage_history_fallbacks;
    }
    if (!observed.changed) {
        return;
    }
    if (!precise || old.identity != identity || old.mapping_epoch != epoch || observed.fallback) {
        full_damage = true;
        return;
    }
    const auto changed = history.Since(old.observed_revision, query, epoch);
    const auto mapped = effects::MapRect(changed.damage, source, destination);
    if (!mapped || changed.fallback) {
        full_damage = true;
        return;
    }
    damage = effects::Union(damage, *mapped);
}

void Walk::Dependency(wlr_scene_buffer *buffer, const LogicalRect &destination)
{
    if (paint_contents) {
        if (auto it = paint_contents->find(buffer); it != paint_contents->end()) {
            const auto &paint = *it->second;
            if (!paint.valid) {
                dependency_changed = full_damage = true;
                return;
            }
            const bool precise = buffer->transform == WL_OUTPUT_TRANSFORM_NORMAL &&
                                 buffer->src_box.width == 0 && destination == paint.bounds;
            if (!precise) {
                dependency_changed = full_damage = true;
                Value(paint.identity);
                Value(paint.generation);
                return;
            }
            ObserveDependency(buffer, paint.history, paint.identity, 0, footprint, paint.bounds,
                              destination, precise);
            return;
        }
    }
    auto *scene_surface = wlr_scene_surface_try_from_buffer(buffer);
    if (!scene_surface || !contents) {
        dependency_changed = full_damage = true;
        return;
    }
    auto it = contents->find(scene_surface->surface);
    if (it == contents->end() || !it->second.initialized) {
        dependency_changed = full_damage = true;
        return;
    }
    const auto &content = it->second;
    LogicalRect source{0, 0, double(content.mapping.width), double(content.mapping.height)};
    const auto &clip = scene_surface->clip;
    const bool clipped = clip.width > 0 && clip.height > 0;
    if (clipped) {
        source = {double(clip.x), double(clip.y),
                  double(std::min(clip.width, content.mapping.width - clip.x)),
                  double(std::min(clip.height, content.mapping.height - clip.y))};
    }
    const auto query = effects::MapRect(footprint, destination, source);
    const auto integral = [](double value) {
        return std::isfinite(value) && std::floor(value) == value;
    };
    const bool fractional_source =
        content.mapping.has_source &&
        (!integral(content.mapping.source_x) || !integral(content.mapping.source_y) ||
         !integral(content.mapping.source_width) || !integral(content.mapping.source_height));
    if (!query || fractional_source ||
        (clipped && (content.mapping.has_source || content.mapping.has_destination))) {
        dependency_changed = full_damage = true;
        Value(content.identity);
        Value(content.history.Revision());
        if (counters) {
            ++counters->damage_history_fallbacks;
        }
        return;
    }
    // Restrict partial propagation to unscaled, unclipped normal native mappings.
    // Other mappings keep existing cache observation but publish full material damage.
    const bool precise = !clipped && !content.mapping.has_source &&
                         !content.mapping.has_destination &&
                         buffer->transform == WL_OUTPUT_TRANSFORM_NORMAL &&
                         source.width == destination.width && source.height == destination.height;
    ObserveDependency(buffer, content.history, content.identity, content.mapping_epoch, *query,
                      source, destination, precise);
}
} // namespace prism::wm::effect_detail
