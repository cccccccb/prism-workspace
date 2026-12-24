#pragma once

#include "prism/runtime/scene_snapshot.hpp"

#include <memory>
#include <span>
#include <variant>
#include <vector>

namespace prism::runtime {
struct RectVisual {
    bool operator==(const RectVisual &) const = default;
    contracts::Color color;
    std::optional<contracts::Gradient> gradient;
    std::optional<contracts::LogicalRect> local_rect{};
};

struct RoundedRectVisual {
    bool operator==(const RoundedRectVisual &) const = default;
    double radius;
    contracts::Color color;
    std::optional<contracts::Gradient> gradient;
    std::optional<contracts::LogicalRect> local_rect{};
};

struct ImageVisual {
    bool operator==(const ImageVisual &) const = default;
    contracts::ResourceId image;
    contracts::ImageFit fit;
};

struct TextVisual {
    bool operator==(const TextVisual &) const = default;
    ShapedText shaped;
    double font_size;
    contracts::Color color;
    TextTransitionVisual transition{};
};

struct TextSelectionVisual {
    bool operator==(const TextSelectionVisual &) const = default;
    std::vector<contracts::LogicalRect> rectangles;
    contracts::Color color;
};

struct BorderVisual {
    bool operator==(const BorderVisual &) const = default;
    double radius;
    double width;
    contracts::Color color;
    std::optional<contracts::Gradient> gradient;
};

struct ShadowVisual {
    bool operator==(const ShadowVisual &) const = default;
    double radius;
    double blur;
    double offset_y;
    contracts::Color color;
    bool inset;
    double offset_x{0};
    double spread{0};
    contracts::ShadowStyle style{contracts::ShadowStyle::Normal};
    std::optional<contracts::Gradient> gradient;
};

struct IconVisual {
    bool operator==(const IconVisual &) const = default;
    std::string name;
    std::string icon_theme;
    contracts::IconPalette palette;
    double padding;
};

struct ExternalSurfaceVisual {
    bool operator==(const ExternalSurfaceVisual &) const = default;
    std::string stream_id;
    contracts::ImageFit fit{contracts::ImageFit::Contain};
    double radius{0.0};
};

using Visual = std::variant<RectVisual, RoundedRectVisual, ImageVisual, TextVisual, BorderVisual,
                            ShadowVisual, IconVisual, TextSelectionVisual, ExternalSurfaceVisual>;

// Immutable visual values shared by render generations and primitive caches.
// Consumers can replace a payload, but cannot mutate a published one.
class VisualContent {
public:
    VisualContent() = default;
    explicit VisualContent(std::vector<Visual> values);
    std::span<const Visual> Values() const noexcept;
    bool operator==(const VisualContent &) const;

private:
    std::shared_ptr<const std::vector<Visual>> values_;
};

struct RenderNode {
    contracts::NodeId id{};
    contracts::LogicalRect bounds{};
    std::shared_ptr<const contracts::Contour> contour;
    bool visible{true};
    bool floating{false};
    bool has_floating_subtree{false};
    bool clip{false};
    double clip_radius{0};
    bool presentation_scope{false};
    double backdrop_blur{0};
    VisualPresentation presentation{};
    VisualContent visuals;
    std::vector<contracts::NodeId> children;
    std::uint64_t source_revision{0};
    std::uint64_t render_generation{0};
    std::uint64_t subtree_revision{0};
    std::optional<contracts::LogicalRect> cache_local_ink;
};

class PaintBuilderState;
std::shared_ptr<PaintBuilderState> MakePaintBuilderState();

struct RenderTree {
    contracts::NodeId root{};
    std::vector<RenderNode> nodes;
    // UI/preparation-owner-only memoization. Published drawing values contain no live tree.
    std::shared_ptr<PaintBuilderState> paint_state{MakePaintBuilderState()};
    const RenderNode &Get(contracts::NodeId id) const;
};

// Snapshot and previous tree remain immutable and alive until Take/cancellation.
class RenderTreeBuildWork {
public:
    RenderTreeBuildWork(const SceneSnapshot &, const RenderTree *previous = nullptr);
    RenderTreeBuildWork(const SceneSnapshot &, std::shared_ptr<const RenderTree> previous);
    bool Advance(std::size_t, std::chrono::steady_clock::time_point);
    bool Ready() const noexcept;
    std::size_t CompletedWork() const noexcept;
    RenderTree Take();

private:
    struct Visit {
        contracts::NodeId id;
        std::size_t child{};
    };

    const SceneSnapshot &snapshot_;
    std::shared_ptr<const RenderTree> previous_owner_;
    const RenderTree *previous_;
    RenderTree tree_;
    std::vector<bool> visible_;
    std::vector<Visit> pending_;
    std::vector<std::uint32_t> post_order_;
    std::size_t cursor_{}, post_cursor_{}, completed_{};
    bool failed_{}, consumed_{};
};

class RenderTreeBuilder {
public:
    static RenderTree Build(const SceneSnapshot &snapshot, const RenderTree *previous = nullptr);
};
} // namespace prism::runtime
