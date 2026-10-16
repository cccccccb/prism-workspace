#pragma once

#include "prism/contracts/paint_content.hpp"
#include "prism/runtime/render_tree.hpp"
#include <array>
#include <map>
#include <optional>
#include <tuple>

namespace prism::runtime {

// CPU drawing-value memoization owned by one Scene/preparation thread. None of
// this mutable state is published with the immutable content references.
class PaintBuilderState {
public:
    enum class Part : std::size_t { Shadows, Visuals, Accents, Inner, Node, Count };
    using PrimitiveCommands = std::array<std::vector<contracts::DrawCommand>, 3>;
    using Primitives = std::array<std::shared_ptr<const contracts::PaintContent>, 3>;

    bool MatchesPrimitives(const RenderNode &, contracts::ResourceId font);
    const Primitives &GetPrimitives(contracts::NodeId);
    void SetPrimitives(const RenderNode &, contracts::ResourceId font, PrimitiveCommands);
    std::shared_ptr<const contracts::PaintContent> Publish(contracts::NodeId, Part,
                                                           std::vector<contracts::DrawCommand>);
    std::shared_ptr<const contracts::PaintContent>
    PublishRange(contracts::NodeId parent, std::size_t begin, std::size_t end,
                 std::vector<contracts::DrawCommand>);
    std::unique_ptr<contracts::PaintPublicationWork>
        BeginPublish(contracts::NodeId, Part, std::vector<contracts::DrawCommand>);
    void RememberPrimitives(const RenderNode &, contracts::ResourceId, Primitives);
    using RangeKey = std::tuple<std::uint32_t, std::uint32_t, std::size_t, std::size_t>;

    struct PruneCursor {
        std::optional<std::uint32_t> node;
        std::optional<RangeKey> range;
        bool entries_done{};
    };

    bool PruneNext(const RenderTree &, PruneCursor &);
    void Prune(const RenderTree &);

private:
    struct PrimitiveSource {
        contracts::LogicalRect bounds;
        std::shared_ptr<const contracts::Contour> contour;
        VisualContent visuals;
    };

    struct Entry {
        contracts::NodeId node{};
        contracts::ResourceId font{};
        std::array<contracts::PaintContentId, static_cast<std::size_t>(Part::Count)> ids{};
        std::optional<PrimitiveSource> source;
        Primitives primitives;
    };

    Entry &Find(contracts::NodeId);
    void Retire(Entry &);

    contracts::PaintContentPool pool_;
    std::map<std::uint32_t, Entry> entries_;
    std::map<RangeKey, contracts::PaintContentId> ranges_;
};
} // namespace prism::runtime
