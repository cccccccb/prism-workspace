#include "prism/runtime/region_transaction.hpp"
#include "scene_p.hpp"
#include <stdexcept>

namespace prism::runtime {
namespace {
ShapedText UnavailableRegionShaper(std::string_view, double)
{
    throw std::logic_error("Region projection requires its owner shaping scope");
}
} // namespace

struct PreparedRegionTransaction::Pending {
    contracts::NodeId source;
    std::optional<Blueprint> blueprint;
    contracts::NodeId parent;
    std::size_t depth{1};
};

Scene::Node *Scene::CopyRegionNode(const Node &source, Scene &candidate, std::size_t depth) const
{
    if (candidate.node_count_ >= 8192 || depth > 64) {
        throw std::length_error("Combined scene node or depth limit");
    }
    auto node = std::make_unique<Node>(source.id, *candidate.node_records_);
    node->revision = source.revision;
    node->state_values = source.state_values;
    node->decorative = source.decorative;
    node->topology = source.topology;
    node->layout = source.layout;
    node->runtime.editor = source.runtime.editor.ProjectVisualState();
    node->runtime.interaction = source.runtime.interaction;
    node->runtime.popup_token = source.runtime.popup_token;
    node->runtime.popup_anchor = source.runtime.popup_anchor;
    node->runtime.control_revision = source.runtime.control_revision;
    if (candidate.nodes_.size() <= node->id.index) {
        candidate.nodes_.resize(node->id.index + 1);
    }
    if (candidate.nodes_[node->id.index]) {
        throw std::logic_error("Duplicate retained node identity");
    }
    candidate.nodes_[node->id.index] = node.get();
    ++candidate.node_count_;
    if (!node->Content().region.empty() &&
        !candidate.regions_.emplace(node->Content().region, node->id).second) {
        throw std::invalid_argument("Duplicate region in preparation");
    }
    for (const auto &binding : node->Content().descriptor->bindings) {
        candidate.bindings_[binding.name].push_back({node->id, binding.target});
    }
    Blueprint model;
    model.model_contract = node->Content().descriptor->model_contract;
    candidate.InitializeNodeModels(model);

    return candidate.AdoptNode(std::move(node));
}

std::unique_ptr<PreparedRegionTransaction>
Scene::PrepareRegions(std::span<const RegionUpdate> updates, const BindingValues &values,
                      bool replacement)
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
            throw std::invalid_argument("Unknown, duplicate or mounted region");
        }
    }
    for (const auto &update : updates) {
        for (const auto *node = Parent(*Find(regions_.at(update.region))); node;
             node = Parent(*node)) {
            if (names.contains(node->Content().region)) {
                throw std::invalid_argument("Overlapping region transaction");
            }
        }
    }

    auto prepared = std::unique_ptr<PreparedRegionTransaction>(new PreparedRegionTransaction);
    if (next_region_generation_ > UINT32_MAX) {
        throw std::overflow_error("Scene region generation exhausted");
    }
    prepared->identity_ = {input_scene_id_, transaction_revision_,
                           static_cast<std::uint32_t>(next_region_generation_++)};
    prepared->updates_.assign(updates.begin(), updates.end());
    prepared->candidate_.reset(
        new Scene(EmptyConstruction{}, UnavailableRegionShaper, font_, theme_));
    auto &candidate = *prepared->candidate_;
    candidate.node_records_ = node_records_->Fork();
    candidate.model_values_ = MergedModels(values);
    prepared->pending_.push_back({root_->id, {}, {}, 1});
    // Reserve final slots before constructing replacement nodes. Concurrent
    // candidates may use the same slots, but have distinct reserved generations.
    std::vector<bool> available(nodes_.size());
    for (std::size_t index = 0; index < nodes_.size(); ++index) {
        available[index] = !nodes_[index];
    }
    std::vector<const Node *> removed;
    for (const auto &name : names) {
        for (const auto &child : Children(*Find(regions_.at(name)))) {
            CollectNodes(*child, removed);
        }
    }
    for (const auto *node : removed) {
        available[node->id.index] = true;
        candidate.node_records_->Reserve(node->id);
        candidate.node_records_->RemovePrepared(node->id);
    }
    // Do not pin excluded subtrees through otherwise shared base pages.
    candidate.node_records_->Seal();
    for (std::size_t index = 0; index < available.size(); ++index) {
        if (available[index]) {
            prepared->available_slots_.push_back(static_cast<std::uint32_t>(index));
        }
    }
    prepared->next_slot_ = static_cast<std::uint32_t>(nodes_.size());
    if (scene_detail::ValidSize(viewport_)) {
        candidate.SetViewport(viewport_);
    }
    return prepared;
}

PreparedRegionTransaction::PreparedRegionTransaction() = default;

bool Scene::AdvanceRegions(PreparedRegionTransaction &transaction, std::size_t max_nodes,
                           std::chrono::steady_clock::time_point deadline)
{
    if (!max_nodes || !IsCurrent(transaction) ||
        transaction.state_ == RegionPreparationState::Failed || transaction.Consumed()) {
        throw std::logic_error("Stale, failed or consumed region preparation");
    }
    if (transaction.Ready()) {
        return true;
    }
    auto &pending_ = transaction.pending_;
    auto &candidate_ = transaction.candidate_;
    auto &updates_ = transaction.updates_;
    try {
        std::size_t advanced = 0;
        while (!pending_.empty() && advanced < max_nodes &&
               std::chrono::steady_clock::now() < deadline) {
            auto work = std::move(pending_.back());
            pending_.pop_back();
            Scene::Node *node{};
            std::vector<Blueprint> children;
            RegionUpdate *replacement = nullptr;
            const auto *source = work.source ? Find(work.source) : nullptr;
            if (work.source && !source) {
                throw std::logic_error("Retained node identity expired");
            }
            if (source) {
                node = CopyRegionNode(*source, *candidate_, work.depth);
                const auto found =
                    std::find_if(updates_.begin(), updates_.end(), [source](const auto &u) {
                        return u.region == source->Content().region;
                    });
                if (found != updates_.end()) {
                    replacement = &*found;
                    node->EditContent().region_mounted = true;
                    node->topology.ClearChildren();
                }
            } else {
                children = std::move(work.blueprint->children);
                node = candidate_->MakeShallowNode(std::move(*work.blueprint), work.depth,
                                                   transaction.AllocateNodeId());
            }
            auto *raw = node;
            auto *parent = work.parent ? candidate_->EditNode(work.parent) : nullptr;
            if (work.parent && !parent) {
                throw std::logic_error("Candidate parent identity expired");
            }
            raw->topology.SetParent(work.parent);
            if (parent) {
                if (!source) {
                    parent->topology.AppendChild(node->id);
                }
            } else {
                candidate_->root_ = node;
            }
            if (replacement) {
                // PrepareRegions already froze this owned subtree. Submission
                // only needs the region name, so transfer it into construction.
                pending_.push_back({{}, std::move(replacement->content), raw->id, work.depth + 1});
            } else if (source) {
                const auto &ids = source->topology.Children();
                for (auto child = ids.rbegin(); child != ids.rend(); ++child) {
                    pending_.push_back({*child, {}, raw->id, work.depth + 1});
                }
            } else {
                raw->topology.ReserveChildren(children.size());
                for (auto child = children.rbegin(); child != children.rend(); ++child) {
                    pending_.push_back({{}, std::move(*child), raw->id, work.depth + 1});
                }
            }
            ++advanced;
        }
        if (pending_.empty()) {
            candidate_->PrepareInteractionTree();
            transaction.state_ = RegionPreparationState::Ready;
        }
        return transaction.Ready();
    } catch (...) {
        transaction.state_ = RegionPreparationState::Failed;
        throw;
    }
}

bool Scene::IsCurrent(const PreparedRegionTransaction &prepared) const noexcept
{
    return prepared.identity_.scene == input_scene_id_ &&
           prepared.identity_.revision == transaction_revision_;
}

contracts::NodeId PreparedRegionTransaction::AllocateNodeId()
{
    const auto slot = next_available_ < available_slots_.size()
                          ? available_slots_[next_available_++]
                          : next_slot_++;
    if (slot >= 8192) {
        throw std::length_error("Combined scene node slot limit");
    }
    return {slot, identity_.node_generation};
}

RegionTransactionIdentity PreparedRegionTransaction::Identity() const noexcept
{
    return identity_;
}

RegionPreparationState PreparedRegionTransaction::State() const noexcept
{
    return state_;
}

bool PreparedRegionTransaction::Ready() const noexcept
{
    return state_ == RegionPreparationState::Ready;
}

std::size_t PreparedRegionTransaction::ConstructedNodes() const noexcept
{
    return candidate_ ? candidate_->node_count_ : 0;
}

PreparedRegionTransaction::~PreparedRegionTransaction() = default;

bool PreparedRegionTransaction::Consumed() const noexcept
{
    return state_ == RegionPreparationState::Consumed;
}
} // namespace prism::runtime
