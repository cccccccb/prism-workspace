#pragma once
#include "prism/runtime/render_tree.hpp"
#include "prism/runtime/subtree_paint.hpp"
#include <optional>
#include <vector>

namespace prism::runtime {
class DisplayListBuildWork {
public:
    DisplayListBuildWork(const RenderTree &, contracts::WindowId, contracts::ResourceId,
                         std::uint64_t generation,
                         std::vector<contracts::DrawCommand> before_floating = {});
    ~DisplayListBuildWork();
    bool Advance(std::size_t, std::chrono::steady_clock::time_point);
    bool Ready() const noexcept;
    std::size_t CompletedWork() const noexcept;
    contracts::DisplayList Take();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class DisplayListBuilder {
public:
    static contracts::DisplayList Build(const RenderTree &tree, contracts::WindowId window,
                                        contracts::ResourceId font, std::uint64_t generation);
    // Copies only the resolved subtree and its ancestor drawing context. Image
    // and backdrop dependencies require resource leases and are not exportable.
    static std::optional<contracts::DisplayList>
    BuildSubtree(const RenderTree &tree, contracts::NodeId root, contracts::WindowId window,
                 contracts::ResourceId font, std::uint64_t generation);
    static std::optional<SubtreePaint> CaptureSubtree(const RenderTree &, contracts::NodeId root,
                                                      contracts::ResourceId font);
    // Captures in-window subtree content for lifecycle exit animations:
    // preserves ancestor clips inside window root, strips root's own
    // presentation scope to avoid double transforms, and collects image IDs.
    static std::optional<SubtreePaint>
    CaptureSubtreeContent(const RenderTree &, contracts::NodeId root, contracts::ResourceId font,
                          std::vector<contracts::ResourceId> *image_ids = nullptr);
    // Replays the full resolved tree in its original order, with one group
    // opacity at the selected subtree. Zero omits it; one preserves Build's
    // exact commands. The same resource eligibility as BuildSubtree applies.
    // Invalid opacity throws; unavailable or unsupported roots return nullopt.
    static std::optional<contracts::DisplayList>
    BuildWithSubtreeOpacity(const RenderTree &tree, contracts::NodeId root, double opacity,
                            contracts::WindowId window, contracts::ResourceId font,
                            std::uint64_t generation);
};
} // namespace prism::runtime
