#include "prism/runtime/scene_snapshot.hpp"
#include "scene_p.hpp"
#include <stdexcept>

namespace prism::runtime {
bool Scene::ApplyTheme(const contracts::ThemeSnapshot &theme, std::string *diagnostic)
{
    try {
        if (!root_) {
            throw std::invalid_argument("Scene candidate has been consumed");
        }
        contracts::ValidateTheme(theme);
        if (theme_ && *theme_ == theme) {
            if (diagnostic) {
                diagnostic->clear();
            }
            return true;
        }
        Scene candidate(CurrentBlueprint(*root_), shaper_, font_, theme, model_values_);
        CopyResources(*root_, candidate, *candidate.root_);
        ValidateCandidate(candidate, {});
        std::vector<std::pair<Node *, Node *>> pairs;
        CollectPairs(*root_, candidate, *candidate.root_, pairs);
        Dirty affected = Dirty::None;
        const bool controls_changed =
            !theme_ || ResolveControlStyle(*theme_) != ResolveControlStyle(theme) ||
            theme_->icon_theme != theme.icon_theme || theme_->gradients != theme.gradients ||
            theme_->strings != theme.strings;
        for (const auto &[live, prepared] : pairs) {
            if (!IsVisible(*live)) {
                continue;
            }
            if (live->Content().contour_spec != prepared->Content().contour_spec) {
                affected = affected | Dirty::Layout | Dirty::Paint | Dirty::Composite;
            }
            const auto &ls = live->Content().style;
            const auto &ps = prepared->Content().style;
            if (ls.background_gradient != ps.background_gradient ||
                ls.border_gradient != ps.border_gradient ||
                ls.shadow_gradient != ps.shadow_gradient ||
                ls.ambient_shadow_blur != ps.ambient_shadow_blur ||
                ls.ambient_shadow_y != ps.ambient_shadow_y ||
                ls.ambient_shadow_spread != ps.ambient_shadow_spread ||
                ls.ambient_shadow_color != ps.ambient_shadow_color) {
                affected = affected | Dirty::Paint;
            }
            for (std::size_t id = 0; id < prism::ui::kPropCount; ++id) {
                const auto property = static_cast<DslProperty>(id);
                if (!prism::ui::MetaOf(property).Has(prism::ui::PropFlags::SceneBound)) {
                    continue;
                }
                if (property != DslProperty::Material &&
                    CurrentProperty(*live, property) !=
                        candidate.CurrentProperty(*prepared, property)) {
                    const auto *descriptor = NodeProperty(*live, property);
                    if (descriptor) {
                        affected = affected | descriptor->affects;
                    }
                }
            }
        }
        if (controls_changed) {
            affected = affected | Dirty::Paint;
        }

        PrepareContentPublication(pairs);

        CancelAnimations();
        theme_.swap(candidate.theme_);
        CommitValues(pairs);
        node_records_->Seal();
        ReconcileInput();
        state_styles_dirty_ = true;
        ResolveStateTargets(AnimationNowNs(), false);
        ++transaction_revision_;
        Invalidate(affected);
        hit_geometry_dirty_ = true;
        input_dirty_ = true;
        if (diagnostic) {
            diagnostic->clear();
        }
        return true;
    } catch (const std::exception &error) {
        if (diagnostic) {
            *diagnostic = error.what();
        }
        return false;
    }
}
} // namespace prism::runtime
