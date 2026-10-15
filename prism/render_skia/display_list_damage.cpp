#include "prism/contracts/paint_content.hpp"
#include "prism/runtime/buffer_damage.hpp"
#include "render_geometry_p.hpp"
#include <limits>
#include <optional>
#include <unordered_map>
#include <variant>
#include <vector>

namespace prism::render_skia::detail {
namespace {
struct DrawState {
    SkMatrix matrix{SkMatrix::I()};
    SkRect clip;
    bool transparent{false};
    std::size_t scope{};
};

struct Scope {
    std::size_t parent{};
    const contracts::DrawCommand *command{};
};

struct Ink {
    const contracts::DrawCommand *command{};
    std::size_t scope{};
    std::optional<contracts::DamageRect> damage;
};

class DamageTraversal {
public:
    DamageTraversal(int width, int height) : state_{SkMatrix::I(), SkRect::MakeWH(width, height)}
    {
    }

    bool Push(const contracts::DrawCommand &command)
    {
        stack_.push_back(state_);
        scopes.push_back({state_.scope, &command});
        state_.scope = scopes.size() - 1;

        if (const auto *transform = std::get_if<contracts::PushTransform>(&command)) {
            state_.matrix = SkMatrix::Concat(state_.matrix, TransformMatrix(*transform));
            // The presentation contract currently exposes positive axis scales
            // and translations. Other affine operations retain full repair.
            return state_.matrix.isFinite() && state_.matrix.isScaleTranslate() &&
                   state_.matrix.getScaleX() > 0 && state_.matrix.getScaleY() > 0;
        }
        if (const auto *transform = std::get_if<contracts::PushProjectiveTransform>(&command)) {
            state_.matrix = SkMatrix::Concat(state_.matrix, TransformMatrix(*transform));
            SkMatrix inverse;
            return state_.matrix.isFinite() && state_.matrix.invert(&inverse);
        }
        if (const auto *opacity = std::get_if<contracts::PushOpacity>(&command)) {
            state_.transparent = state_.transparent || opacity->opacity == 0;
            return true;
        }

        SkRect clip;
        if (const auto *rect = std::get_if<contracts::PushClipRect>(&command)) {
            // Rect-preserving transforms have the same outward device clip in
            // Replay. Arbitrary skewed hard clips retain the full repair gate.
            if (!state_.matrix.rectStaysRect()) {
                return false;
            }
            clip = HardClipBounds(rect->bounds, state_.matrix);
        } else if (const auto *rounded = std::get_if<contracts::PushClipRoundedRect>(&command)) {
            if (!MapDeviceBounds(state_.matrix, ToSkRect(rounded->bounds), &clip)) {
                return false;
            }
            clip.outset(2, 2);
        } else {
            const auto &contour = std::get<contracts::PushClipContour>(command);
            if (!MapDeviceBounds(state_.matrix, ToSkRect(contracts::ContourBounds(contour.contour)),
                                 &clip)) {
                return false;
            }
            clip.outset(2, 2);
        }
        if (!clip.isFinite()) {
            return false;
        }
        if (!state_.clip.intersect(clip)) {
            state_.clip.setEmpty();
        }
        return true;
    }

    void Pop()
    {
        state_ = stack_.back();
        stack_.pop_back();
    }

    bool AddInk(const contracts::DrawCommand &command, const ResourceTable &resources,
                std::optional<contracts::DamageRect> &damage) const
    {
        if (state_.transparent || state_.clip.isEmpty()) {
            return true;
        }

        SkRect bounds;
        if (!DeviceInkBounds(command, resources, state_.matrix, &bounds)) {
            return false;
        }
        if (bounds.isEmpty()) {
            return true;
        }
        // Device AA and hinted glyphs may touch adjacent pixels. Guard after
        // mapping so small scales retain a full device-space safety margin.
        bounds.outset(2, 2);
        if (!bounds.intersect(state_.clip)) {
            return true;
        }
        SkIRect rounded;
        bounds.roundOut(&rounded);
        damage = contracts::DamageRect{rounded.x(), rounded.y(), rounded.width(), rounded.height()};
        return true;
    }

    bool Build(const contracts::PaintCommandView &view, const ResourceTable &resources)
    {
        ink.reserve(view.Commands().size());
        for (const auto *command : view.Commands()) {
            if (std::holds_alternative<contracts::PushClipRect>(*command) ||
                std::holds_alternative<contracts::PushClipRoundedRect>(*command) ||
                std::holds_alternative<contracts::PushClipContour>(*command) ||
                std::holds_alternative<contracts::PushTransform>(*command) ||
                std::holds_alternative<contracts::PushProjectiveTransform>(*command) ||
                std::holds_alternative<contracts::PushOpacity>(*command)) {
                if (!Push(*command)) {
                    return false;
                }
            } else if (std::holds_alternative<contracts::PopClip>(*command) ||
                       std::holds_alternative<contracts::PopTransform>(*command) ||
                       std::holds_alternative<contracts::PopOpacity>(*command)) {
                Pop();
            } else {
                ink.push_back({command, state_.scope, {}});
                if (!AddInk(*command, resources, ink.back().damage)) {
                    return false;
                }
            }
        }
        return true;
    }

    std::vector<Ink> ink;
    std::vector<Scope> scopes{{}};

private:
    DrawState state_;
    std::vector<DrawState> stack_;
};

// Matched leaves form an order-preserving subsequence. Scope correspondence is
// one-to-one: merging two opacity layers must not look like unchanged leaves
// merely because their numerical opacity and transforms happen to match.
class Matching {
public:
    Matching(const DamageTraversal &old, const DamageTraversal &next)
        : old_(old), next_(next), old_scopes_(old.scopes.size(), Unmatched),
          new_scopes_(next.scopes.size(), Unmatched)
    {
        old_scopes_[0] = new_scopes_[0] = 0;
    }

    bool Equal(std::size_t before, std::size_t after)
    {
        const auto &a = old_.ink[before];
        const auto &b = next_.ink[after];
        if (a.command != b.command && *a.command != *b.command) {
            return false;
        }
        auto left = a.scope;
        auto right = b.scope;
        while (left && right) {
            if (++comparisons_ > ComparisonLimit ||
                (old_scopes_[left] != Unmatched && old_scopes_[left] != right) ||
                (new_scopes_[right] != Unmatched && new_scopes_[right] != left) ||
                *old_.scopes[left].command != *next_.scopes[right].command) {
                return false;
            }
            left = old_.scopes[left].parent;
            right = next_.scopes[right].parent;
        }
        if (left || right) {
            return false;
        }
        left = a.scope;
        right = b.scope;
        while (left) {
            old_scopes_[left] = right;
            new_scopes_[right] = left;
            left = old_.scopes[left].parent;
            right = next_.scopes[right].parent;
        }
        return true;
    }

    bool Exhausted() const
    {
        return comparisons_ > ComparisonLimit;
    }

private:
    static constexpr std::size_t Unmatched = std::numeric_limits<std::size_t>::max();
    static constexpr std::size_t ComparisonLimit = 1000000;
    const DamageTraversal &old_;
    const DamageTraversal &next_;
    std::vector<std::size_t> old_scopes_, new_scopes_;
    std::size_t comparisons_{};
};

struct Occurrence {
    std::size_t index{}, count{};
};

using Occurrences = std::unordered_map<const contracts::DrawCommand *, Occurrence>;

Occurrences Index(std::span<const Ink> ink, std::size_t begin, std::size_t end)
{
    Occurrences result;
    for (auto i = begin; i < end; ++i) {
        auto &entry = result[ink[i].command];
        entry.index = i;
        ++entry.count;
    }
    return result;
}

void AppendDamage(contracts::DamageRegion &damage, const Ink &ink)
{
    if (ink.damage) {
        damage.rects.push_back(*ink.damage);
    }
}
} // namespace

contracts::DamageRegion CompareDisplayListDamage(const contracts::DisplayList &previous,
                                                 const contracts::DisplayList &next, int width,
                                                 int height, const ResourceTable &resources)
{
    const contracts::PaintCommandView old_commands(previous);
    const contracts::PaintCommandView new_commands(next);
    DamageTraversal old(width, height);
    DamageTraversal current(width, height);
    if (!old.Build(old_commands, resources) || !current.Build(new_commands, resources)) {
        return contracts::DamageRegion::Full();
    }

    Matching matching(old, current);
    std::vector<bool> old_matched(old.ink.size()), new_matched(current.ink.size());
    std::size_t prefix = 0;
    while (prefix < old.ink.size() && prefix < current.ink.size() &&
           matching.Equal(prefix, prefix)) {
        old_matched[prefix] = new_matched[prefix] = true;
        ++prefix;
    }
    auto old_end = old.ink.size();
    auto new_end = current.ink.size();
    while (old_end > prefix && new_end > prefix && matching.Equal(old_end - 1, new_end - 1)) {
        old_matched[--old_end] = new_matched[--new_end] = true;
    }

    // Immutable paint contents retain primitive addresses across frames. Only
    // unique occurrences are anchors; shared/repeated instances may have
    // different scopes and order. Unmatched occurrences contribute their ink.
    const auto old_index = Index(old.ink, prefix, old_end);
    const auto new_index = Index(current.ink, prefix, new_end);
    auto cursor = prefix;
    for (auto i = prefix; i < new_end; ++i) {
        const auto found = old_index.find(current.ink[i].command);
        if (found == old_index.end() || found->second.count != 1 ||
            new_index.at(current.ink[i].command).count != 1 || found->second.index < cursor) {
            continue;
        }
        const auto position = found->second.index;
        if (matching.Equal(position, i)) {
            old_matched[position] = new_matched[i] = true;
            cursor = position + 1;
        }
    }
    if (matching.Exhausted()) {
        return contracts::DamageRegion::Full();
    }

    contracts::DamageRegion damage;
    for (std::size_t i = 0; i < old.ink.size(); ++i) {
        if (!old_matched[i]) {
            AppendDamage(damage, old.ink[i]);
        }
    }
    for (std::size_t i = 0; i < current.ink.size(); ++i) {
        if (!new_matched[i]) {
            AppendDamage(damage, current.ink[i]);
        }
    }
    return runtime::NormalizeDamage(
        damage, {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)});
}
} // namespace prism::render_skia::detail
