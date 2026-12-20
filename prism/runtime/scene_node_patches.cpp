#include "prism/runtime/theme_tokens.hpp"
#include "scene_p.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace prism::runtime {

namespace {

enum class PatchKind : std::uint8_t {
    Literal,
    ThemeValue,
    ThemeGradient,
    InlineGradient,
};

bool IsPatchableProperty(DslProperty target) noexcept
{
    switch (target) {
    case DslProperty::Source:
    case DslProperty::Material:
    case DslProperty::PopupFor:
    case DslProperty::TooltipFor:
        return false;
    default:
        return true;
    }
}

bool SupportsGradientProperty(DslProperty target) noexcept
{
    switch (target) {
    case DslProperty::Background:
    case DslProperty::BorderColor:
    case DslProperty::ShadowColor:
        return true;
    default:
        return false;
    }
}

void AssignStyleGradient(Style &style, DslProperty target, std::optional<contracts::Gradient> grad)
{
    switch (target) {
    case DslProperty::Background:
        style.background_gradient = std::move(grad);
        break;
    case DslProperty::BorderColor:
        style.border_gradient = std::move(grad);
        break;
    case DslProperty::ShadowColor:
        style.shadow_gradient = std::move(grad);
        break;
    default:
        break;
    }
}

bool AffectsInputGeometry(DslProperty prop, Dirty affects) noexcept
{
    if (Has(affects, Dirty::Layout)) {
        return true;
    }
    switch (prop) {
    case DslProperty::Visible:
    case DslProperty::Enabled:
    case DslProperty::Action:
    case DslProperty::HoverAction:
        return true;
    default:
        return false;
    }
}

} // namespace

struct Scene::NodePatchApplier {
    struct ResolvedPatch {
        contracts::NodeId node_id;
        DslProperty prop{DslProperty::Width};
        Dirty affects{Dirty::None};
        PatchKind kind{PatchKind::Literal};
        PropertyValue literal;
        ThemeRef theme_ref;
        GradientSpecRef gradient_spec;
        std::optional<contracts::Gradient> gradient;
    };

    Scene &scene;

    bool ResolveLiteral(const Node &node, const PropertyValue &lit, ResolvedPatch &out) const
    {
        if (!scene.ValidNodeProperty(node, out.prop, lit)) {
            return false;
        }
        const auto kind = node.Content().kind;
        if (out.prop == DslProperty::Text && (kind == Kind::TextField || kind == Kind::TextArea) &&
            !scene_detail::ValidEditorText(kind, std::get<std::string>(lit))) {
            return false;
        }
        out.kind = PatchKind::Literal;
        out.literal = lit;
        return true;
    }

    bool ResolveTheme(const Node &node, const PropertyDescriptor &descriptor, const ThemeRef &ref,
                      ResolvedPatch &out) const
    {
        if (!scene.theme_) {
            return false;
        }
        if (const auto grad = contracts::ThemeGradientValue(*scene.theme_, ref.name)) {
            if (!SupportsGradientProperty(out.prop)) {
                return false;
            }
            out.kind = PatchKind::ThemeGradient;
            out.theme_ref = ref;
            out.gradient = *grad;
            return true;
        }

        const auto val = ResolveThemeToken(*scene.theme_, ref.name);
        if (!val || !(descriptor.sources & SourceBit(ValueSource::Theme)) ||
            !scene.ValidNodeProperty(node, out.prop, *val)) {
            return false;
        }
        out.kind = PatchKind::ThemeValue;
        out.theme_ref = ref;
        out.literal = *val;
        return true;
    }

    bool ResolveGradientSpec(const GradientSpecRef &spec, ResolvedPatch &out) const
    {
        if (!SupportsGradientProperty(out.prop)) {
            return false;
        }
        const auto *theme = scene.theme_ ? &(*scene.theme_) : nullptr;
        const auto parsed = contracts::ParseGradientSpec(
            spec.spec, [theme](std::string_view token) -> std::optional<contracts::Color> {
                return theme ? contracts::ThemeColorValue(*theme, token) : std::nullopt;
            });
        if (!parsed) {
            return false;
        }
        out.kind = PatchKind::InlineGradient;
        out.gradient_spec = spec;
        out.gradient = *parsed;
        return true;
    }

    std::optional<ResolvedPatch> ResolveOne(const NodePatch &patch) const
    {
        if (patch.source_key == 0 || !IsPatchableProperty(patch.property)) {
            return std::nullopt;
        }
        const auto found = scene.keyed_nodes_.find(patch.source_key);
        if (found == scene.keyed_nodes_.end()) {
            return std::nullopt;
        }
        const Node *node = scene.Find(found->second);
        if (!node ||
            !(node->Content().descriptor->allowed_properties & PropertyBit(patch.property))) {
            return std::nullopt;
        }
        const auto *descriptor = scene.NodeProperty(*node, patch.property);
        if (!descriptor) {
            return std::nullopt;
        }

        ResolvedPatch out;
        out.node_id = node->id;
        out.prop = patch.property;
        out.affects = descriptor->affects;

        const bool ok = std::visit(
            [&](const auto &payload) -> bool {
                using PayloadT = std::decay_t<decltype(payload)>;
                if constexpr (std::is_same_v<PayloadT, PropertyValue>) {
                    return ResolveLiteral(*node, payload, out);
                } else if constexpr (std::is_same_v<PayloadT, ThemeRef>) {
                    return ResolveTheme(*node, *descriptor, payload, out);
                } else {
                    return ResolveGradientSpec(payload, out);
                }
            },
            patch.value);
        return ok ? std::optional<ResolvedPatch>(std::move(out)) : std::nullopt;
    }

    bool ResolveBatch(std::span<const NodePatch> patches,
                      std::vector<ResolvedPatch> &resolved) const
    {
        resolved.reserve(patches.size());
        for (const auto &patch : patches) {
            auto entry = ResolveOne(patch);
            if (!entry) {
                return false;
            }
            resolved.push_back(std::move(*entry));
        }
        return true;
    }

    void CommitOne(const ResolvedPatch &entry, Dirty &affected, bool &input_affected)
    {
        Node *node = scene.EditNode(entry.node_id);
        if (!node) {
            return;
        }

        auto &content = node->EditContent();
        std::erase_if(content.gradient_specs, [prop = entry.prop](const GradientSpecRef &item) {
            return item.target == prop;
        });

        switch (entry.kind) {
        case PatchKind::InlineGradient:
            content.authored.ClearThemeRef(entry.prop);
            content.authored.MarkExplicit(entry.prop);
            content.gradient_specs.push_back(entry.gradient_spec);
            AssignStyleGradient(content.style, entry.prop, entry.gradient);
            break;
        case PatchKind::ThemeGradient:
            content.authored.SetThemeRef(entry.theme_ref);
            AssignStyleGradient(content.style, entry.prop, entry.gradient);
            break;
        case PatchKind::ThemeValue:
            AssignStyleGradient(content.style, entry.prop, std::nullopt);
            content.authored.SetThemeRef(entry.theme_ref);
            content.authored.SetResolved(entry.prop, entry.literal);
            scene.ApplyCachedProperty(*node, entry.prop, entry.literal);
            break;
        case PatchKind::Literal:
            content.authored.ClearThemeRef(entry.prop);
            AssignStyleGradient(content.style, entry.prop, std::nullopt);
            content.authored.SetAuthored(entry.prop, entry.literal);
            scene.ApplyCachedProperty(*node, entry.prop, entry.literal);
            break;
        }

        ++node->revision;
        affected = affected | entry.affects;
        input_affected = input_affected || AffectsInputGeometry(entry.prop, entry.affects);
    }

    void Finalize(Dirty affected, bool input_affected)
    {
        scene.node_records_->Seal();
        if (input_affected) {
            scene.ReconcileInput();
            scene.hit_geometry_dirty_ = true;
            scene.input_dirty_ = true;
            scene.input_snapshot_dirty_ = true;
        }
        scene.state_styles_dirty_ = true;
        scene.ResolveStateTargets(scene.AnimationNowNs(), false);
        ++scene.transaction_revision_;
        scene.Invalidate(affected != Dirty::None ? affected : Dirty::Paint);
    }
};

bool Scene::ApplyNodePatches(std::span<const NodePatch> patches)
{
    if (!root_ || patches.empty()) {
        return true;
    }

    NodePatchApplier applier{*this};
    std::vector<NodePatchApplier::ResolvedPatch> resolved;
    if (!applier.ResolveBatch(patches, resolved)) {
        return false;
    }

    Dirty affected = Dirty::None;
    bool input_affected = false;
    for (const auto &entry : resolved) {
        applier.CommitOne(entry, affected, input_affected);
    }

    applier.Finalize(affected, input_affected);
    return true;
}

} // namespace prism::runtime
