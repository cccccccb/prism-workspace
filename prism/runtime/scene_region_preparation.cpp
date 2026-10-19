#include "prism/runtime/region_transaction.hpp"
#include "scene_global_validation_p.hpp"
#include "scene_p.hpp"
#include "scene_region_p.hpp"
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

const Scene::Node *Scene::ProjectRegionNode(const Node &source, Scene &candidate, std::size_t depth,
                                            bool writable) const
{
    if (candidate.node_count_ >= 8192 || depth > 64) {
        throw std::length_error("Combined scene node or depth limit");
    }
    const Node *node{};
    if (writable) {
        node =
            candidate.AdoptNode(std::make_unique<Node>(source.Project(*candidate.node_records_)));
    } else {
        if (!candidate.node_views_) {
            candidate.node_views_ = std::make_unique<NodeViews>();
        }
        node = candidate.node_views_->Add(source.Project(*candidate.node_records_));
    }
    if (candidate.nodes_.size() <= node->id.index) {
        candidate.nodes_.resize(node->id.index + 1);
    }
    if (candidate.nodes_[node->id.index]) {
        throw std::logic_error("Duplicate retained node identity");
    }
    candidate.nodes_[node->id.index] = node;
    if (candidate.node_owners_.size() <= node->id.index) {
        candidate.node_owners_.resize(node->id.index + 1);
    }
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

    return node;
}

std::unique_ptr<PreparedRegionTransaction>
Scene::PrepareRegions(std::span<const RegionUpdate> updates, const BindingValues &values,
                      bool replacement)
{
    if (updates.empty()) {
        throw std::invalid_argument("Empty region transaction");
    }
    return PrepareTransaction(updates, values, replacement);
}

std::unique_ptr<PreparedRegionTransaction> Scene::PrepareBindings(const BindingValues &values)
{
    return PrepareTransaction({}, values, false);
}

std::unique_ptr<PreparedRegionTransaction>
Scene::PrepareTransaction(std::span<const RegionUpdate> updates, const BindingValues &values,
                          bool replacement)
{
    if (!root_) {
        throw std::invalid_argument("Scene candidate has been consumed");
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

bool Scene::AdvanceRegions(PreparedRegionTransaction &transaction, std::size_t max_work,
                           std::chrono::steady_clock::time_point deadline)
{
    if (!max_work || !IsCurrent(transaction) ||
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
        while (advanced < max_work && std::chrono::steady_clock::now() < deadline) {
            ++transaction.completed_work_;
            if (pending_.empty()) {
                ++advanced;
                if (candidate_->AdvanceRegionValidation(transaction)) {
                    transaction.state_ = RegionPreparationState::Ready;
                    break;
                }
                continue;
            }
            auto work = std::move(pending_.back());
            pending_.pop_back();
            const Scene::Node *node{};
            std::vector<Blueprint> children;
            RegionUpdate *replacement = nullptr;
            const auto *source = work.source ? Find(work.source) : nullptr;
            if (work.source && !source) {
                throw std::logic_error("Retained node identity expired");
            }
            if (source) {
                const auto found =
                    std::find_if(updates_.begin(), updates_.end(), [source](const auto &u) {
                        return u.region == source->Content().region;
                    });
                replacement = found != updates_.end() ? &*found : nullptr;
                node = ProjectRegionNode(*source, *candidate_, work.depth,
                                         !work.parent || replacement);
                if (replacement) {
                    auto *editable = candidate_->EditNode(node->id);
                    editable->EditContent().region_mounted = true;
                    editable->topology.ClearChildren();
                    node = editable;
                }
            } else {
                children = std::move(work.blueprint->children);
                node = candidate_->MakeShallowNode(std::move(*work.blueprint), work.depth,
                                                   transaction.AllocateNodeId());
            }
            if (!source) {
                auto *editable = candidate_->EditNode(node->id);
                editable->topology.SetParent(work.parent);
                if (work.parent) {
                    auto *parent = candidate_->EditNode(work.parent);
                    if (!parent) {
                        throw std::logic_error("Candidate parent identity expired");
                    }
                    parent->topology.AppendChild(node->id);
                }
            }
            if (!work.parent) {
                candidate_->root_ = candidate_->EditNode(node->id);
                node = candidate_->root_;
            }
            const auto *raw = node;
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
                candidate_->EditNode(raw->id)->topology.ReserveChildren(children.size());
                for (auto child = children.rbegin(); child != children.rend(); ++child) {
                    pending_.push_back({{}, std::move(*child), raw->id, work.depth + 1});
                }
            }
            transaction.validation_order_.push_back(raw->id);
            ++advanced;
        }
        return transaction.Ready();
    } catch (...) {
        transaction.state_ = RegionPreparationState::Failed;
        throw;
    }
}

bool Scene::AdvanceRegionValidation(PreparedRegionTransaction &transaction)
{
    using Phase = PreparedRegionTransaction::ValidationPhase;
    auto &phase = transaction.validation_phase_;
    auto &cursor = transaction.validation_cursor_;
    if (phase == Phase::Global) {
        if (!transaction.global_validation_) {
            transaction.global_validation_ = std::make_unique<GlobalValidation>();
        }
        if (AdvanceGlobalValidation(*transaction.global_validation_)) {
            phase = Phase::Scroll;
        }
        return false;
    }
    if (cursor == transaction.validation_order_.size()) {
        cursor = 0;
        if (phase == Phase::State) {
            state_styles_dirty_ = false;
            return true;
        }
        phase = static_cast<Phase>(static_cast<unsigned>(phase) + 1);
        if (phase == Phase::State) {
            transaction.validation_time_ = AnimationNowNs();
        }
        return false;
    }

    const auto id = transaction.validation_order_[cursor];
    const auto *node = Find(id);
    if (!node) {
        throw std::logic_error("Region validation identity expired");
    }
    const Node *owner = nullptr;
    bool decorative = false;
    if (phase == Phase::Interaction || phase == Phase::Binding) {
        for (const auto *parent = Parent(*node); parent; parent = Parent(*parent)) {
            decorative = decorative || parent->Content().kind == Kind::Visual;
            if (!owner && IsInteractionOwner(parent->Content().kind)) {
                owner = parent;
            }
        }
    }
    switch (phase) {
    case Phase::Scroll:
        ValidateScrollNode(*node);
        break;
    case Phase::Slider:
        ValidateSliderNode(*node);
        break;
    case Phase::Choice:
        ValidateChoiceNode(*node);
        break;
    case Phase::Interaction:
        ValidateInteractionNode(*node, owner, decorative);
        break;
    case Phase::Binding:
        BindInteractionNode(*node, owner, decorative);
        break;
    case Phase::State:
        if (!node->state_values.empty()) {
            ResolveNodeStateTargets(*EditNode(id), transaction.validation_time_, false);
        }
        break;
    case Phase::Global:
        throw std::logic_error("Invalid region validation phase");
    }
    ++cursor;
    return false;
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
