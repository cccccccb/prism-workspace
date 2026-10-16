#include "prism/contracts/display_list_validation.hpp"
#include "prism/runtime/region_transaction.hpp"
#include "prism/runtime/render_tree.hpp"
#include "prism/runtime/scene_construction.hpp"
#include "scene_p.hpp"
#include "scene_region_p.hpp"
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
    return found == regions_.end() ? contracts::NodeId{} : found->second;
}

bool Scene::RegionMounted(std::string_view region) const
{
    const auto found = regions_.find(std::string(region));
    return found != regions_.end() && Find(found->second)->Content().region_mounted;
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
            found == regions_.end() ||
            (Find(found->second)->Content().region_mounted && !replacement)) {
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

void Scene::CollectPairs(Node &live, Scene &target, Node &candidate,
                         std::vector<std::pair<Node *, Node *>> &pairs)
{
    pairs.emplace_back(&live, &candidate);
    if (Children(live).size() != target.Children(candidate).size()) {
        throw std::invalid_argument("Candidate topology differs from scene");
    }
    for (std::size_t i = 0; i < Children(live).size(); ++i) {
        CollectPairs(*MutableChildren(live)[i], target, *target.MutableChildren(candidate)[i],
                     pairs);
    }
}

void Scene::CollectMountPairs(Node &live, const Scene &target, const Node &candidate,
                              const std::set<std::string> &updates, RegionPairs &pairs)
{
    pairs.emplace_back(&live, &candidate);
    if (updates.contains(live.Content().region)) {
        return;
    }
    if (Children(live).size() != target.Children(candidate).size()) {
        throw std::invalid_argument("Candidate topology differs outside region");
    }
    for (std::size_t i = 0; i < Children(live).size(); ++i) {
        CollectMountPairs(*MutableChildren(live)[i], target, *target.Children(candidate)[i],
                          updates, pairs);
    }
}

std::vector<std::pair<Scene::Node *, Scene::Node *>>
Scene::PrepareRegionPublication(Scene &candidate, RegionPairs &pairs)
{
    std::vector<std::pair<Node *, Node *>> changed;
    for (auto &[live, projected] : pairs) {
        // Binding/layout validation can promote a read projection. Resolve the
        // current candidate by identity rather than retaining its old address.
        projected = candidate.Find(projected->id);
        if (!projected || live->id != projected->id ||
            node_owners_.at(live->id.index).get() != live) {
            throw std::logic_error("Retained region identity changed");
        }
        const auto *owned = candidate.node_owners_.at(projected->id.index).get();
        const auto *stored = owned                   ? owned
                             : candidate.node_views_ ? candidate.node_views_->Find(projected->id)
                                                     : nullptr;
        if (stored != projected) {
            throw std::logic_error("Retained region storage changed");
        }
        if (&live->Content() == &projected->Content() && live->layout.SameAs(projected->layout) &&
            live->topology.SharesRecordWith(projected->topology) &&
            live->runtime.popup_token == projected->runtime.popup_token &&
            live->runtime.popup_anchor == projected->runtime.popup_anchor) {
            continue;
        }
        auto *editable = candidate.EditNode(projected->id);
        changed.emplace_back(live, editable);
        projected = editable;
    }
    PrepareContentPublication(changed);
    return changed;
}

void Scene::CollectNodes(const Node &node, std::vector<const Node *> &nodes) const
{
    nodes.push_back(&node);
    for (auto *child : Children(node)) {
        CollectNodes(*child, nodes);
    }
}

void Scene::CopyResources(const Node &live, Scene &target, Node &candidate) const
{
    if (live.Content().contour_source && candidate.Content().contour_source &&
        *live.Content().contour_source == *candidate.Content().contour_source) {
        candidate.EditContent().contour_source = live.Content().contour_source;
        candidate.EditContent().contour = live.Content().contour;
    }
    if (live.Content().contour_recipe &&
        live.Content().contour_recipe == candidate.Content().contour_recipe) {
        candidate.EditContent().contour = live.Content().contour;
        candidate.EditContent().contour_prepared = live.Content().contour_prepared;
        candidate.EditContent().contour_request = live.Content().contour_request;
    }
    candidate.EditContent().popup_placement = live.Content().popup_placement;
    candidate.runtime.popup_token = live.runtime.popup_token;
    candidate.runtime.popup_anchor = live.runtime.popup_anchor;
    candidate.layout.scroll_offset = live.layout.scroll_offset;
    if (live.Content().image == candidate.Content().image) {
        candidate.EditContent().intrinsic_size = live.Content().intrinsic_size;
        candidate.EditContent().image_ready = live.Content().image_ready;
    }
    if (Children(live).size() != target.Children(candidate).size()) {
        throw std::invalid_argument("Resource candidate topology differs");
    }
    for (std::size_t i = 0; i < Children(live).size(); ++i) {
        CopyResources(*Children(live)[i], target, *target.MutableChildren(candidate)[i]);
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
            const auto &shape = node->layout.Shape();
            const auto &bounds = node->layout.bounds;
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
            if (node && candidate.IsVisible(*node) && node->Content().style.backdrop_blur > 0) {
                ++effects;
            }
        }
        if (effects > 8) {
            throw std::length_error("Surface effect region limit is 8");
        }
    }
}

void Scene::PrepareContentPublication(const std::vector<std::pair<Node *, Node *>> &pairs)
{
    for (const auto &[live, candidate] : pairs) {
        if (&live->Content() != &candidate->Content()) {
            live->PrepareContentWrite();
            candidate->PrepareContentWrite();
        }
    }
}

void Scene::CommitValues(const std::vector<std::pair<Node *, Node *>> &pairs) noexcept
{
    for (const auto &[live, candidate] : pairs) {
        const auto &before = live->Content();
        const auto &after = candidate->Content();
        if (before.text != after.text) {
            // Publish changed text with its prepared editor; unchanged text
            // preserves live selection and undo history.
            std::swap(live->runtime.editor, candidate->runtime.editor);
            live->runtime.text_cells.clear();
        }
        if (before.kind == Kind::Slider && before.value != after.value) {
            ++live->runtime.control_revision;
        }
        if (before.checked != after.checked) {
            ++live->runtime.control_revision;
        }
        if (before.selected_key != after.selected_key) {
            ++live->runtime.control_revision;
        }
        live->runtime.popup_token = candidate->runtime.popup_token;
        live->runtime.popup_anchor = candidate->runtime.popup_anchor;
        if (&before != &after) {
            live->SwapContent(*candidate);
        }
        live->layout.Swap(candidate->layout);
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
        CopyResources(*root_, candidate, *candidate.root_);
        ValidateCandidate(candidate, values);
        std::vector<std::pair<Node *, Node *>> pairs;
        CollectPairs(*root_, candidate, *candidate.root_, pairs);
        PrepareContentPublication(pairs);

        CommitValues(pairs);
        model_values_.swap(candidate.model_values_);
        ReconcileCommittedAnimations(pairs);
        node_records_->Seal();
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

bool Scene::CommitRegions(PreparedRegionTransaction &prepared, const BindingValues &values,
                          std::string *diagnostic)
{
    try {
        if (!IsCurrent(prepared) || !prepared.Ready() || !prepared.candidate_ ||
            prepared.candidate_->theme_ != theme_ || prepared.candidate_->font_ != font_) {
            throw std::invalid_argument("Stale or consumed region preparation");
        }
        auto &candidate = *prepared.candidate_;
        const auto &updates = prepared.updates_;
        std::set<std::string> names;
        for (const auto &update : updates) {
            names.insert(update.region);
        }
        RegionPairs pairs;
        CollectMountPairs(*root_, candidate, *candidate.root_, names, pairs);
        for (const auto &[live, prepared] : pairs) {
            // These live values can change without staling the transaction.
            // Conservatively rebuild geometry when synchronizing a difference.
            const bool image_changed =
                live->Content().image == prepared->Content().image &&
                (live->Content().intrinsic_size != prepared->Content().intrinsic_size ||
                 live->Content().image_ready != prepared->Content().image_ready);
            if (live->runtime.popup_token != prepared->runtime.popup_token ||
                live->runtime.popup_anchor != prepared->runtime.popup_anchor ||
                live->layout.scroll_offset != prepared->layout.scroll_offset || image_changed) {
                candidate.Invalidate(Dirty::Layout | Dirty::Paint);
                candidate.hit_geometry_dirty_ = true;
                candidate.input_dirty_ = true;
                auto *editable = candidate.EditNode(prepared->id);
                editable->runtime.popup_token = live->runtime.popup_token;
                editable->runtime.popup_anchor = live->runtime.popup_anchor;
                editable->layout.scroll_offset = live->layout.scroll_offset;
                if (image_changed) {
                    auto &changed = editable->EditContent();
                    changed.intrinsic_size = live->Content().intrinsic_size;
                    changed.image_ready = live->Content().image_ready;
                }
            }
        }
        {
            const PreparedRegionTransaction::ShapingScope scope(prepared, *this);
            ValidateCandidate(candidate, values);
        }
        std::vector<const Node *> added;
        std::vector<std::pair<Node *, Node *>> replacements;
        std::vector<const Node *> removed;
        bool replaces_owner_modal = false;
        for (const auto &name : names) {
            auto *live = EditNode(regions_.at(name));
            if (owner_modal_ && DescendantOf(Find(owner_modal_->root), *live)) {
                replaces_owner_modal = true;
            }
            auto *prepared = candidate.EditNode(candidate.regions_.at(name));
            replacements.emplace_back(live, prepared);
            for (auto *child : Children(*live)) {
                CollectNodes(*child, removed);
            }
            for (auto *child : candidate.Children(*prepared)) {
                candidate.CollectNodes(*child, added);
            }
        }
        const auto changed = PrepareRegionPublication(candidate, pairs);
        for (const auto *node : added) {
            node_records_->Reserve(node->id);
        }
        for (const auto *node : removed) {
            node_records_->Reserve(node->id);
        }

        // Retired node descriptors must be read before their record slots can
        // be reused by the incoming generation. All page allocation is done.
        DropAnimationsForNodes(removed);
        // Preparation already validated uniqueness and built the final identity
        // indices. Retained nodes keep their IDs when their live addresses win;
        // added nodes keep theirs when ownership moves out of the candidate.
        // Unchanged read projections need no writable owner: swapping an empty
        // candidate slot transfers the existing live owner just as directly.
        // Index publication needs no rebuilding or node-table allocation. The
        // subsequent interaction reconciliation still runs on the owner thread.
        CommitValues(changed);
        ReconcileCommittedAnimations(changed);
        for (const auto *node : added) {
            node_records_->PublishPrepared(node->id, *candidate.node_records_, node->id);
            candidate.EditNode(node->id)->RebindRecords(*node_records_);
        }
        for (const auto *node : removed) {
            node_records_->RemovePrepared(node->id);
        }
        node_records_->Seal();
        for (auto &[live, prepared] : replacements) {
            live->topology.Swap(prepared->topology);
        }
        for (const auto &[live, projected] : pairs) {
            node_owners_[live->id.index].swap(candidate.node_owners_[live->id.index]);
            candidate.nodes_[live->id.index] = live;
        }
        node_owners_.swap(candidate.node_owners_);
        nodes_.swap(candidate.nodes_);
        node_count_ = candidate.node_count_;
        BindInteractionTree(*root_, nullptr, false);
        CancelHiddenAnimations();
        bindings_.swap(candidate.bindings_);
        model_contracts_.swap(candidate.model_contracts_);
        model_slots_.swap(candidate.model_slots_);
        model_values_.swap(candidate.model_values_);
        regions_.swap(candidate.regions_);
        if (replaces_owner_modal) {
            FinishOwnerModal(OwnerModalCloseReason::Unavailable);
        }
        ReconcileInput();
        const auto now = AnimationNowNs();
        for (auto *node : added) {
            ResolveNodeStateTargets(*EditNode(node->id), now, false);
        }
        state_styles_dirty_ = true;
        ResolveStateTargets(now, true);
        candidate.nodes_.clear();
        candidate.node_count_ = 0;
        candidate.bindings_.clear();
        candidate.regions_.clear();
        candidate.root_ = nullptr;
        candidate.node_owners_.clear();
        candidate.render_tree_.reset();
        prepared.candidate_.reset();
        prepared.state_ = RegionPreparationState::Consumed;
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
