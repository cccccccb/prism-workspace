#include "paint_builder_state_p.hpp"
#include <stdexcept>
#include <utility>

namespace prism::runtime {
namespace {
bool SameContour(const std::shared_ptr<const contracts::Contour> &a,
                 const std::shared_ptr<const contracts::Contour> &b)
{
    return a == b || (a && b && *a == *b);
}

bool Present(const RenderTree &tree, contracts::NodeId id)
{
    return id && id.index < tree.nodes.size() && tree.nodes[id.index].id == id;
}
} // namespace

std::shared_ptr<PaintBuilderState> MakePaintBuilderState()
{
    return std::make_shared<PaintBuilderState>();
}

void PaintBuilderState::Retire(Entry &entry)
{
    for (auto id : entry.ids) {
        pool_.Retire(id);
    }
}

PaintBuilderState::Entry &PaintBuilderState::Find(contracts::NodeId node)
{
    if (!node || node.index >= 8192) {
        throw std::invalid_argument("Paint node index exceeds Scene budget");
    }
    auto [it, inserted] = entries_.try_emplace(node.index);
    auto &entry = it->second;
    if (!inserted && entry.node == node) {
        return entry;
    }

    if (!inserted) {
        Retire(entry);
    }
    entry = {};
    entry.node = node;
    for (auto &id : entry.ids) {
        id = pool_.Reserve();
    }
    return entry;
}

bool PaintBuilderState::MatchesPrimitives(const RenderNode &node, contracts::ResourceId font)
{
    const auto &entry = Find(node.id);
    // Only primitive inputs belong in this cache key. Shared visual identity
    // skips glyph/selection comparisons for unchanged render generations.
    return entry.source && entry.font == font && entry.source->bounds == node.bounds &&
           SameContour(entry.source->contour, node.contour) &&
           entry.source->visuals == node.visuals;
}

const PaintBuilderState::Primitives &PaintBuilderState::GetPrimitives(contracts::NodeId id)
{
    return Find(id).primitives;
}

void PaintBuilderState::SetPrimitives(const RenderNode &node, contracts::ResourceId font,
                                      PrimitiveCommands commands)
{
    auto &entry = Find(node.id);
    Primitives prepared;
    for (std::size_t i = 0; i < prepared.size(); ++i) {
        prepared[i] = pool_.Publish(entry.ids[i], std::move(commands[i]));
    }

    entry.source = PrimitiveSource{node.bounds, node.contour, node.visuals};
    entry.font = font;
    entry.primitives = std::move(prepared);
}

std::shared_ptr<const contracts::PaintContent>
PaintBuilderState::Publish(contracts::NodeId node, Part part,
                           std::vector<contracts::DrawCommand> commands)
{
    const auto index = static_cast<std::size_t>(part);
    if (index >= static_cast<std::size_t>(Part::Count)) {
        throw std::invalid_argument("Invalid paint content part");
    }
    return pool_.Publish(Find(node).ids[index], std::move(commands));
}

std::shared_ptr<const contracts::PaintContent>
PaintBuilderState::PublishRange(contracts::NodeId parent, std::size_t begin, std::size_t end,
                                std::vector<contracts::DrawCommand> commands)
{
    if (!parent || begin > end || end > 8192) {
        throw std::invalid_argument("Invalid paint child range");
    }
    const RangeKey key{parent.index, parent.generation, begin, end};
    auto it = ranges_.find(key);
    if (it == ranges_.end()) {
        if (ranges_.size() >= 8192) {
            throw std::length_error("Paint child range budget exceeded");
        }
        it = ranges_.emplace(key, pool_.Reserve()).first;
    }
    return pool_.Publish(it->second, std::move(commands));
}

void PaintBuilderState::Prune(const RenderTree &tree)
{
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (Present(tree, it->second.node)) {
            ++it;
        } else {
            Retire(it->second);
            it = entries_.erase(it);
        }
    }
    for (auto it = ranges_.begin(); it != ranges_.end();) {
        const auto &[index, generation, begin, end] = it->first;
        const contracts::NodeId id{index, generation};
        if (Present(tree, id) && end <= tree.Get(id).children.size()) {
            ++it;
        } else {
            pool_.Retire(it->second);
            it = ranges_.erase(it);
        }
    }
}
} // namespace prism::runtime
