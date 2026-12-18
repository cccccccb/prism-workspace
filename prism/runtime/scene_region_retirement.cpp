#include "prism/runtime/render_tree.hpp"

#include "scene_p.hpp"

namespace prism::runtime {
static bool RetireRenderNode(std::shared_ptr<RenderTree> &tree)
{
    if (!tree) {
        return false;
    }
    if (tree.use_count() > 1) {
        tree.reset();
        return true;
    }
    if (tree->nodes.empty()) {
        return false;
    }
    tree->nodes.pop_back();
    return true;
}

bool Scene::RetirementPending() const noexcept
{
    return static_cast<bool>(retired_region_);
}

bool Scene::RetireRegionStep()
{
    auto &retired = *retired_region_;
    if (!retired.node_owners_.empty()) {
        retired.node_owners_.pop_back();
    } else if (retired.node_views_ && !retired.node_views_->pages.empty()) {
        retired.node_views_->pages.pop_back();
    } else if (retired.node_records_->ReleaseLastPage()) {
        // A record page has a fixed storage granularity, independent of target.
    } else if (RetireRenderNode(retired.render_tree_) ||
               RetireRenderNode(retired.retired_render_tree_)) {
    } else if (!retired.bindings_.empty()) {
        retired.bindings_.erase(retired.bindings_.begin());
    } else if (!retired.regions_.empty()) {
        retired.regions_.erase(retired.regions_.begin());
    } else if (!retired.model_slots_.empty()) {
        retired.model_slots_.erase(retired.model_slots_.begin());
    } else if (!retired.model_values_.empty()) {
        retired.model_values_.erase(retired.model_values_.begin());
    } else if (!retired.model_contracts_.empty()) {
        retired.model_contracts_.pop_back();
    } else {
        retired_region_.reset();
        return true;
    }
    return false;
}

std::size_t Scene::AdvanceRetirement(std::size_t max_work,
                                     std::chrono::steady_clock::time_point deadline)
{
    std::size_t completed{};
    while (retired_region_ && completed < max_work && std::chrono::steady_clock::now() < deadline) {
        ++completed;
        if (RetireRegionStep()) {
            break;
        }
    }
    return completed;
}
} // namespace prism::runtime
