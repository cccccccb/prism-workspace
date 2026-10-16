#include "prism/runtime/region_transaction.hpp"
#include "scene_p.hpp"
#include <stdexcept>

namespace prism::runtime {
struct PreparedRegionTransaction::Pending {
    const Scene::Node *source{};
    std::optional<Blueprint> blueprint;
    Scene::Node *parent{};
    std::size_t depth{1};
};

std::unique_ptr<Scene::Node> Scene::CopyRegionNode(const Node &source, Scene &candidate,
                                                   std::size_t depth) const
{
    if (candidate.nodes_.size() >= 8192 || depth > 64) {
        throw std::length_error("Combined scene node or depth limit");
    }
    auto node = std::make_unique<Node>();
    static_cast<NodeValues &>(*node) = static_cast<const NodeValues &>(source);
    node->id = {static_cast<std::uint32_t>(candidate.nodes_.size()), 1};
    node->parent = node->state_owner = nullptr;
    candidate.nodes_.push_back(node.get());
    candidate.node_generations_.push_back(1);
    if (!node->region.empty() && !candidate.regions_.emplace(node->region, node.get()).second) {
        throw std::invalid_argument("Duplicate region in preparation");
    }
    for (const auto &binding : node->descriptor->bindings) {
        candidate.bindings_[binding.name].push_back({node.get(), binding.target});
    }
    Blueprint model;
    model.model_contract = node->descriptor->model_contract;
    candidate.InitializeNodeModels(model);

    return node;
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
            found == regions_.end() || (found->second->region_mounted && !replacement)) {
            throw std::invalid_argument("Unknown, duplicate or mounted region");
        }
    }
    for (const auto &update : updates) {
        for (const auto *node = regions_.at(update.region)->parent; node; node = node->parent) {
            if (names.contains(node->region)) {
                throw std::invalid_argument("Overlapping region transaction");
            }
        }
    }

    auto prepared = std::unique_ptr<PreparedRegionTransaction>(new PreparedRegionTransaction);
    prepared->owner_ = input_scene_id_;
    prepared->revision_ = transaction_revision_;
    prepared->updates_.assign(updates.begin(), updates.end());
    prepared->candidate_.reset(new Scene(EmptyConstruction{}, shaper_, font_, theme_));
    auto &candidate = *prepared->candidate_;
    candidate.model_values_ = MergedModels(values);
    prepared->source_ = this;
    prepared->lifetime_ = region_lifetime_;
    prepared->pending_.push_back({root_.get(), {}, nullptr, 1});
    if (scene_detail::ValidSize(viewport_)) {
        candidate.SetViewport(viewport_);
    }
    return prepared;
}

PreparedRegionTransaction::PreparedRegionTransaction() = default;

bool PreparedRegionTransaction::Advance(std::size_t max_nodes,
                                        std::chrono::steady_clock::time_point deadline)
{
    if (!max_nodes || !candidate_ || failed_ || lifetime_.expired() ||
        source_->transaction_revision_ != revision_) {
        throw std::logic_error("Stale or consumed region preparation");
    }
    try {
        std::size_t advanced = 0;
        while (!pending_.empty() && advanced < max_nodes &&
               std::chrono::steady_clock::now() < deadline) {
            auto work = std::move(pending_.back());
            pending_.pop_back();
            std::unique_ptr<Scene::Node> node;
            std::vector<Blueprint> children;
            RegionUpdate *replacement = nullptr;
            if (work.source) {
                node = source_->CopyRegionNode(*work.source, *candidate_, work.depth);
                const auto found =
                    std::find_if(updates_.begin(), updates_.end(), [&work](const auto &u) {
                        return u.region == work.source->region;
                    });
                if (found != updates_.end()) {
                    replacement = &*found;
                    node->region_mounted = true;
                }
            } else {
                children = std::move(work.blueprint->children);
                node = candidate_->MakeShallowNode(std::move(*work.blueprint), work.depth);
            }
            auto *raw = node.get();
            raw->parent = work.parent;
            if (work.parent) {
                work.parent->children.push_back(std::move(node));
            } else {
                candidate_->root_ = std::move(node);
            }
            if (replacement) {
                // PrepareRegions already froze this owned subtree. Submission
                // only needs the region name, so transfer it into construction.
                pending_.push_back({nullptr, std::move(replacement->content), raw, work.depth + 1});
            } else if (work.source) {
                raw->children.reserve(work.source->children.size());
                for (auto child = work.source->children.rbegin();
                     child != work.source->children.rend(); ++child) {
                    pending_.push_back({child->get(), {}, raw, work.depth + 1});
                }
            } else {
                raw->children.reserve(children.size());
                for (auto child = children.rbegin(); child != children.rend(); ++child) {
                    pending_.push_back({nullptr, std::move(*child), raw, work.depth + 1});
                }
            }
            ++advanced;
        }
        if (pending_.empty() && !ready_) {
            candidate_->PrepareInteractionTree();
            ready_ = true;
        }
        return Ready();
    } catch (...) {
        failed_ = true;
        throw;
    }
}

void PreparedRegionTransaction::Complete()
{
    while (!Ready()) {
        Advance(8192, std::chrono::steady_clock::time_point::max());
    }
}

bool PreparedRegionTransaction::Ready() const noexcept
{
    return candidate_ && ready_ && !failed_;
}

std::size_t PreparedRegionTransaction::ConstructedNodes() const noexcept
{
    return candidate_ ? candidate_->nodes_.size() : 0;
}

PreparedRegionTransaction::~PreparedRegionTransaction() = default;

const Scene &PreparedRegionTransaction::Preview() const
{
    if (!Ready()) {
        throw std::logic_error("Region preparation has been consumed");
    }
    return *candidate_;
}

bool PreparedRegionTransaction::PrepareLayout(const BindingValues &values, std::string *diagnostic)
{
    Complete();
    (void)Preview();
    return candidate_->ProjectPreparedLayout(values, diagnostic);
}

bool PreparedRegionTransaction::SetBinding(std::string_view name, const PropertyValue &value)
{
    Complete();
    (void)Preview();
    return candidate_->SetBinding(name, value);
}

void PreparedRegionTransaction::ResolveLayout()
{
    Complete();
    (void)Preview();
    candidate_->ResolveLayout();
}

std::optional<TextLayoutInfo>
PreparedRegionTransaction::TextLayoutInRegion(std::string_view region) const
{
    return Preview().TextLayoutInRegion(region);
}

std::shared_ptr<const InputSnapshot> PreparedRegionTransaction::CaptureInputSnapshot()
{
    Complete();
    (void)Preview();
    return candidate_->CaptureInputSnapshot();
}

void PreparedRegionTransaction::ImageReady(contracts::ResourceId id, contracts::LogicalSize size)
{
    Complete();
    (void)Preview();
    candidate_->ImageReady(id, size);
}

std::set<std::uint64_t> PreparedRegionTransaction::ReferencedImages() const
{
    std::set<std::uint64_t> result;
    for (const auto *node : Preview().nodes_) {
        if (node && node->image.value) {
            result.insert(node->image.value);
        }
    }
    return result;
}

bool PreparedRegionTransaction::Consumed() const noexcept
{
    return !candidate_;
}
} // namespace prism::runtime
