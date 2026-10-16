#include "prism/contracts/display_list_validation.hpp"
#include "prism/runtime/region_transaction.hpp"
#include "prism/runtime/render_tree.hpp"
#include "prism/runtime/scene_construction.hpp"
#include "scene_p.hpp"
#include <stdexcept>
#include <utility>

namespace prism::runtime {
namespace {
void ApplyRegionUpdates(Blueprint &node, std::span<const RegionUpdate> updates,
                        std::set<std::string> &found, std::size_t &count, std::size_t depth = 1,
                        bool inside_update = false, bool replacement = false)
{
    if (++count > 8192 || depth > 64) {
        throw std::length_error("Combined scene node or depth limit");
    }
    for (const auto &update : updates) {
        if (node.region != update.region) {
            continue;
        }
        if (inside_update || (node.region_mounted && !replacement) ||
            !found.insert(update.region).second) {
            throw std::invalid_argument("Region is already mounted or overlaps another update");
        }
        node.children = {update.content};
        node.region_mounted = true;
        inside_update = true;
        break;
    }
    for (auto &child : node.children) {
        ApplyRegionUpdates(child, updates, found, count, depth + 1, inside_update, replacement);
    }
}

void Success(std::string *diagnostic)
{
    if (diagnostic) {
        diagnostic->clear();
    }
}

bool Failure(std::string *diagnostic, const std::exception &error)
{
    if (diagnostic) {
        *diagnostic = error.what();
    }
    return false;
}
} // namespace

contracts::NodeId Scene::RegionId(std::string_view region) const
{
    const auto found = regions_.find(std::string(region));
    return found == regions_.end() ? contracts::NodeId{} : found->second->id;
}

bool Scene::RegionMounted(std::string_view region) const
{
    const auto found = regions_.find(std::string(region));
    return found != regions_.end() && found->second->region_mounted;
}

Blueprint Scene::RegionBlueprint(std::span<const RegionUpdate> updates) const
{
    return BuildRegionBlueprint(updates, false);
}

Blueprint Scene::BuildRegionBlueprint(std::span<const RegionUpdate> updates, bool replacement) const
{
    if (!root_ || updates.empty()) {
        throw std::invalid_argument("Empty region transaction");
    }
    std::set<std::string> names;
    for (const auto &update : updates) {
        const auto found = regions_.find(update.region);
        if (update.region.empty() || !names.insert(update.region).second ||
            found == regions_.end() || (found->second->region_mounted && !replacement)) {
            throw std::invalid_argument("Unknown, duplicate or already mounted region");
        }
    }
    auto blueprint = CurrentBlueprint(*root_);
    std::set<std::string> found;
    std::size_t count = 0;
    ApplyRegionUpdates(blueprint, updates, found, count, 1, false, replacement);
    if (found.size() != updates.size()) {
        throw std::invalid_argument("Overlapping region transaction");
    }
    return blueprint;
}

void Scene::CollectPairs(Node &live, Node &candidate,
                         std::vector<std::pair<Node *, Node *>> &pairs) const
{
    pairs.emplace_back(&live, &candidate);
    if (live.children.size() != candidate.children.size()) {
        throw std::invalid_argument("Candidate topology differs from scene");
    }
    for (std::size_t i = 0; i < live.children.size(); ++i) {
        CollectPairs(*live.children[i], *candidate.children[i], pairs);
    }
}

void Scene::CollectMountPairs(Node &live, Node &candidate, const std::set<std::string> &updates,
                              std::vector<std::pair<Node *, Node *>> &pairs) const
{
    pairs.emplace_back(&live, &candidate);
    if (updates.contains(live.region)) {
        return;
    }
    if (live.children.size() != candidate.children.size()) {
        throw std::invalid_argument("Candidate topology differs outside region");
    }
    for (std::size_t i = 0; i < live.children.size(); ++i) {
        CollectMountPairs(*live.children[i], *candidate.children[i], updates, pairs);
    }
}

void Scene::CollectNodes(Node &node, std::vector<Node *> &nodes) const
{
    nodes.push_back(&node);
    for (auto &child : node.children) {
        CollectNodes(*child, nodes);
    }
}

void Scene::CopyResources(const Node &live, Node &candidate) const
{
    if (live.contour_source && candidate.contour_source &&
        *live.contour_source == *candidate.contour_source) {
        candidate.contour_source = live.contour_source;
        candidate.contour = live.contour;
    }
    if (live.contour_recipe && live.contour_recipe == candidate.contour_recipe) {
        candidate.contour = live.contour;
        candidate.contour_prepared = live.contour_prepared;
        candidate.contour_request = live.contour_request;
    }
    candidate.popup_placement = live.popup_placement;
    candidate.popup_token = live.popup_token;
    candidate.popup_anchor = live.popup_anchor;
    candidate.scroll_offset = live.scroll_offset;
    if (live.image == candidate.image) {
        candidate.intrinsic_size = live.intrinsic_size;
        candidate.image_ready = live.image_ready;
    }
    if (live.children.size() != candidate.children.size()) {
        throw std::invalid_argument("Resource candidate topology differs");
    }
    for (std::size_t i = 0; i < live.children.size(); ++i) {
        CopyResources(*live.children[i], *candidate.children[i]);
    }
}

void Scene::ProjectCandidateBindings(Scene &candidate, const BindingValues &values) const
{
    if (!candidate.root_) {
        throw std::invalid_argument("Scene candidate has been consumed");
    }
    for (const auto &[name, value] : values) {
        if ((candidate.bindings_.contains(name) || candidate.HasModel(name)) &&
            !candidate.AcceptsBinding(name, value)) {
            throw std::invalid_argument("Invalid mounted binding value: " + name);
        }
    }
    for (const auto &[name, value] : values) {
        if ((candidate.bindings_.contains(name) || candidate.HasModel(name))) {
            candidate.SetBinding(name, value);
        }
    }
    candidate.ValidateTooltipTree();
}

void Scene::ValidateCandidate(Scene &candidate, const BindingValues &values) const
{
    ProjectCandidateBindings(candidate, values);
    if (scene_detail::ValidSize(viewport_)) {
        candidate.SetViewport(viewport_);
        // Always validate freshly generated commands, but keep layout already
        // resolved by preparation. Binding and viewport changes invalidate it.
        candidate.dirty_ = candidate.dirty_ | Dirty::Paint;
        const auto list = candidate.Build({1});
        if (!list) {
            throw std::invalid_argument("Candidate display list is unavailable");
        }
        contracts::ValidateDisplayList(*list);
        for (const auto *node : candidate.nodes_) {
            if (!node) {
                continue;
            }
            const auto &shape = node->shaped;
            const auto &bounds = node->bounds;
            if (!std::isfinite(shape.width) || !std::isfinite(shape.height) || shape.width < 0 ||
                shape.height < 0 || !std::isfinite(bounds.x) || !std::isfinite(bounds.y) ||
                !std::isfinite(bounds.width) || !std::isfinite(bounds.height) || bounds.width < 0 ||
                bounds.height < 0) {
                throw std::invalid_argument("Invalid candidate shaping or layout metrics");
            }
        }
        (void)candidate.SurfaceEffects();
        (void)candidate.InputRegions();
    } else {
        std::size_t effects = 0;
        for (const auto *node : candidate.nodes_) {
            if (node && candidate.IsVisible(*node) && node->style.backdrop_blur > 0) {
                ++effects;
            }
        }
        if (effects > 8) {
            throw std::length_error("Surface effect region limit is 8");
        }
    }
}

void Scene::CommitValues(const std::vector<std::pair<Node *, Node *>> &pairs) noexcept
{
    for (const auto &[live, candidate] : pairs) {
        if (!live->contour || !candidate->contour || *live->contour != *candidate->contour) {
            live->contour.swap(candidate->contour);
        }
        live->contour_spec.swap(candidate->contour_spec);
        live->contour_request.swap(candidate->contour_request);
        live->contour_prepared.swap(candidate->contour_prepared);
        live->popup_placement.swap(candidate->popup_placement);
        std::swap(live->style, candidate->style);
        std::swap(live->presentation, candidate->presentation);
        live->resolved_state_rules.swap(candidate->resolved_state_rules);
        live->properties.swap(candidate->properties);
        live->explicit_properties.swap(candidate->explicit_properties);
        live->theme_refs.swap(candidate->theme_refs);
        live->text.swap(candidate->text);
        live->action.swap(candidate->action);
        live->icon.swap(candidate->icon);
        if (live->kind == Kind::Slider && live->value != candidate->value) {
            ++live->control_revision;
        }
        live->popup_for.swap(candidate->popup_for);
        live->tooltip_for.swap(candidate->tooltip_for);
        live->tooltip_delay_ms = candidate->tooltip_delay_ms;
        live->popup_token = candidate->popup_token;
        live->popup_anchor = candidate->popup_anchor;
        live->scroll_offset = candidate->scroll_offset;
        live->scroll_content_height = candidate->scroll_content_height;
        live->scroll_speed = candidate->scroll_speed;
        live->scroll_part.swap(candidate->scroll_part);
        live->value = candidate->value;
        live->number_domain = candidate->number_domain;
        live->slider_part.swap(candidate->slider_part);
        if (live->checked != candidate->checked) {
            ++live->control_revision;
        }
        live->checked = candidate->checked;
        if (live->selected_key != candidate->selected_key) {
            ++live->control_revision;
        }
        live->selected_key.swap(candidate->selected_key);
        live->option_key.swap(candidate->option_key);
        live->enabled = candidate->enabled;
        live->image = candidate->image;
        live->intrinsic_size = candidate->intrinsic_size;
        live->image_ready = candidate->image_ready;
        live->bounds = candidate->bounds;
        live->shaped.glyphs.swap(candidate->shaped.glyphs);
        live->shaped.width = candidate->shaped.width;
        live->shaped.height = candidate->shaped.height;
        live->region_mounted = candidate->region_mounted;
        ++live->revision;
    }
}

bool Scene::ProjectPreparedLayout(const BindingValues &values, std::string *diagnostic)
{
    try {
        ProjectCandidateBindings(*this, values);
        ResolveLayout();
        Success(diagnostic);
        return true;
    } catch (const std::exception &error) {
        return Failure(diagnostic, error);
    }
}

bool Scene::PrepareDetached(const BindingValues &values, std::string *diagnostic)
{
    try {
        ValidateCandidate(*this, values);
        // Validation builds are not pixel submissions. Keep the validated
        // geometry, but leave a display-list build pending for installation.
        dirty_ = dirty_ | Dirty::Paint;
        Success(diagnostic);
        return true;
    } catch (const std::exception &error) {
        return Failure(diagnostic, error);
    }
}

bool Scene::Preflight(const BindingValues &values, std::string *diagnostic)
{
    try {
        if (!root_) {
            throw std::invalid_argument("Scene candidate has been consumed");
        }
        Scene candidate(CurrentBlueprint(*root_), shaper_, font_, theme_, MergedModels(values));
        CopyResources(*root_, *candidate.root_);
        ValidateCandidate(candidate, values);
        std::vector<std::pair<Node *, Node *>> pairs;
        CollectPairs(*root_, *candidate.root_, pairs);

        CommitValues(pairs);
        model_values_.swap(candidate.model_values_);
        ReconcileCommittedAnimations(pairs);
        CancelHiddenAnimations();
        ++transaction_revision_;
        input_dirty_ = true;
        Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
        ReconcileInput();
        state_styles_dirty_ = true;
        ResolveInteractionStyles();
        Success(diagnostic);
        return true;
    } catch (const std::exception &error) {
        return Failure(diagnostic, error);
    }
}

bool Scene::MountRegions(std::span<const RegionUpdate> updates, const BindingValues &values,
                         std::string *diagnostic)
{
    try {
        auto prepared = PrepareRegions(updates, values);
        return CommitRegions(*prepared, values, diagnostic);
    } catch (const std::exception &error) {
        return Failure(diagnostic, error);
    }
}

bool Scene::ReplaceRegions(std::span<const RegionUpdate> updates, const BindingValues &values,
                           std::string *diagnostic)
{
    try {
        auto prepared = PrepareRegions(updates, values, true);
        return CommitRegions(*prepared, values, diagnostic);
    } catch (const std::exception &error) {
        return Failure(diagnostic, error);
    }
}

bool Scene::CommitRegions(PreparedRegionTransaction &prepared, const BindingValues &values,
                          std::string *diagnostic)
{
    try {
        if (prepared.owner_ != input_scene_id_ || prepared.revision_ != transaction_revision_ ||
            !prepared.candidate_ || prepared.candidate_->theme_ != theme_ ||
            prepared.candidate_->font_ != font_) {
            throw std::invalid_argument("Stale or consumed region preparation");
        }
        prepared.Complete();
        auto &candidate = *prepared.candidate_;
        const auto &updates = prepared.updates_;
        std::set<std::string> names;
        for (const auto &update : updates) {
            names.insert(update.region);
        }
        std::vector<std::pair<Node *, Node *>> pairs;
        CollectMountPairs(*root_, *candidate.root_, names, pairs);
        // A detached candidate never supplies the live owner's shaping service.
        candidate.shaper_ = shaper_;
        for (const auto &[live, prepared] : pairs) {
            // These live values can change without staling the transaction.
            // Conservatively rebuild geometry when synchronizing a difference.
            const bool image_changed = live->image == prepared->image &&
                                       (live->intrinsic_size != prepared->intrinsic_size ||
                                        live->image_ready != prepared->image_ready);
            if (live->popup_token != prepared->popup_token ||
                live->popup_anchor != prepared->popup_anchor ||
                live->scroll_offset != prepared->scroll_offset || image_changed) {
                candidate.Invalidate(Dirty::Layout | Dirty::Paint);
                candidate.hit_geometry_dirty_ = true;
                candidate.input_dirty_ = true;
            }
            prepared->popup_token = live->popup_token;
            prepared->popup_anchor = live->popup_anchor;
            prepared->scroll_offset = live->scroll_offset;
            if (live->image == prepared->image) {
                prepared->intrinsic_size = live->intrinsic_size;
                prepared->image_ready = live->image_ready;
            }
        }
        ValidateCandidate(candidate, values);
        auto next_nodes = nodes_;
        auto next_generations = node_generations_;
        std::vector<Node *> added;
        std::vector<std::pair<Node *, contracts::NodeId>> assigned;
        std::vector<std::pair<Node *, Node *>> replacements;
        std::vector<Node *> removed;
        bool replaces_owner_modal = false;
        for (const auto &name : names) {
            auto *live = regions_.at(name);
            if (owner_modal_ && DescendantOf(Find(owner_modal_->root), *live)) {
                replaces_owner_modal = true;
            }
            auto *prepared = candidate.regions_.at(name);
            replacements.emplace_back(live, prepared);
            for (auto &child : live->children) {
                CollectNodes(*child, removed);
            }
            for (auto &child : prepared->children) {
                CollectNodes(*child, added);
            }
        }
        for (const auto *node : removed) {
            next_nodes[node->id.index] = nullptr;
        }
        std::vector<std::size_t> free_slots;
        for (std::size_t index = 0; index < next_nodes.size(); ++index) {
            if (!next_nodes[index] && next_generations[index] < UINT32_MAX) {
                free_slots.push_back(index);
            }
        }
        std::size_t free_index = 0;
        for (auto *node : added) {
            std::size_t index = next_nodes.size();
            if (free_index < free_slots.size()) {
                index = free_slots[free_index++];
                ++next_generations[index];
                next_nodes[index] = node;
            } else {
                if (index >= UINT32_MAX) {
                    throw std::length_error("Scene NodeId limit");
                }
                next_nodes.push_back(node);
                next_generations.push_back(1);
            }
            assigned.emplace_back(node, contracts::NodeId{static_cast<std::uint32_t>(index),
                                                          next_generations[index]});
        }
        std::unordered_map<std::string, std::vector<BindingTarget>> next_bindings;
        std::unordered_map<std::string, Node *> next_regions;
        for (auto *node : next_nodes) {
            if (!node) {
                continue;
            }
            for (const auto &binding : node->descriptor->bindings) {
                next_bindings[binding.name].push_back({node, binding.target});
            }
            if (!node->region.empty() && !next_regions.emplace(node->region, node).second) {
                throw std::invalid_argument("Duplicate mounted region");
            }
        }
        // Every allocation, projection and whole-scene validation has completed.
        // These moves preserve retained node addresses and cannot fail.
        CommitValues(pairs);
        ReconcileCommittedAnimations(pairs);
        for (auto &[live, prepared] : replacements) {
            live->children.swap(prepared->children);
            for (auto &child : live->children) {
                child->parent = live;
            }
        }
        for (const auto &[node, id] : assigned) {
            node->id = id;
        }
        nodes_.swap(next_nodes);
        node_generations_.swap(next_generations);
        BindInteractionTree(*root_, nullptr, false);
        DropAnimationsForNodes(removed);
        CancelHiddenAnimations();
        bindings_.swap(next_bindings);
        model_contracts_.swap(candidate.model_contracts_);
        model_slots_.swap(candidate.model_slots_);
        model_values_.swap(candidate.model_values_);
        regions_.swap(next_regions);
        if (replaces_owner_modal) {
            FinishOwnerModal(OwnerModalCloseReason::Unavailable);
        }
        ReconcileInput();
        const auto now = AnimationNowNs();
        for (auto *node : added) {
            ResolveNodeStateTargets(*node, now, false);
        }
        state_styles_dirty_ = true;
        ResolveStateTargets(now, true);
        candidate.nodes_.clear();
        candidate.node_generations_.clear();
        candidate.bindings_.clear();
        candidate.regions_.clear();
        candidate.root_.reset();
        candidate.render_tree_.reset();
        prepared.candidate_.reset();
        render_tree_.reset();
        input_dirty_ = true;
        ++transaction_revision_;
        Invalidate(Dirty::Layout | Dirty::Paint | Dirty::Composite);
        Success(diagnostic);
        return true;
    } catch (const std::exception &error) {
        return Failure(diagnostic, error);
    }
}
} // namespace prism::runtime
