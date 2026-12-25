#include "prism/runtime/theme_tokens.hpp"
#include "property_bindings_p.hpp"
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
    RemountKey,
};

bool IsPatchableProperty(DslProperty target) noexcept
{
    return ui::MetaOf(target).Has(ui::PropFlags::Patchable);
}

bool SupportsGradientProperty(DslProperty target) noexcept
{
    return ui::MetaOf(target).Has(ui::PropFlags::GradientCapable);
}

bool AffectsInputGeometry(DslProperty prop, Dirty affects) noexcept
{
    return Has(affects, Dirty::Layout) || ui::MetaOf(prop).Has(ui::PropFlags::AffectsInput);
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
        GradientTemplateRef gradient_template;
        std::optional<contracts::Gradient> gradient;
        std::uint64_t remount_key{0};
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

    bool ResolveGradientTemplateRef(const GradientTemplateRef &spec, ResolvedPatch &out) const
    {
        if (!SupportsGradientProperty(out.prop)) {
            return false;
        }
        const auto *theme = scene.theme_ ? &(*scene.theme_) : nullptr;
        const auto resolved = contracts::ResolveGradientTemplate(
            spec.gradient, [theme](std::string_view token) -> std::optional<contracts::Color> {
                return theme ? contracts::ThemeColorValue(*theme, token) : std::nullopt;
            });
        if (!resolved) {
            return false;
        }
        out.kind = PatchKind::InlineGradient;
        out.gradient_template = spec;
        out.gradient = *resolved;
        return true;
    }

    std::optional<ResolvedPatch> ResolveOne(const NodePatch &patch) const
    {
        if (patch.source_key == 0) {
            return std::nullopt;
        }
        const auto found = scene.keyed_nodes_.find(patch.source_key);
        if (found == scene.keyed_nodes_.end()) {
            return std::nullopt;
        }
        const Node *node = scene.Find(found->second);
        if (!node) {
            return std::nullopt;
        }

        if (const auto *remount = std::get_if<RemountKeyRef>(&patch.value)) {
            ResolvedPatch out;
            out.node_id = node->id;
            out.kind = PatchKind::RemountKey;
            out.affects = Dirty::Paint;
            out.remount_key = remount->remount_key;
            return out;
        }

        if (!IsPatchableProperty(patch.property) ||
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
                } else if constexpr (std::is_same_v<PayloadT, GradientTemplateRef>) {
                    return ResolveGradientTemplateRef(payload, out);
                } else {
                    return false;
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

    void CommitOne(const ResolvedPatch &entry, std::uint64_t now, Dirty &affected,
                   bool &input_affected)
    {
        Node *node = scene.EditNode(entry.node_id);
        if (!node) {
            return;
        }

        const bool text_patch =
            node->Content().kind == Kind::Text && entry.prop == DslProperty::Text &&
            (entry.kind == PatchKind::ThemeValue || entry.kind == PatchKind::Literal);
        const bool track_text_motion =
            text_patch && scene.animation_state_ &&
            node->Content().style.text_motion != contracts::TextMotion::None &&
            !node->Content().descriptor->transitions.empty();
        std::string prev_text;
        std::shared_ptr<const ShapedText> prev_shaped;
        bool prev_shape_dirty = false;
        if (text_patch) {
            const auto *next_str = std::get_if<std::string>(&entry.literal);
            if (next_str && *next_str != node->Content().text) {
                if (track_text_motion) {
                    prev_text = node->Content().text;
                    prev_shaped = node->layout.ShareShape();
                    prev_shape_dirty = node->layout.ShapeDirty();
                }
                node->layout.MarkShapeDirty();
            }
        }

        const bool animatable_patch =
            scene.animation_state_ && !node->Content().descriptor->transitions.empty() &&
            (entry.kind == PatchKind::ThemeValue || entry.kind == PatchKind::Literal) &&
            ui::MetaOf(entry.prop).Has(ui::PropFlags::Animatable) &&
            !scene.IsStateProperty(*node, entry.prop);
        std::optional<PropertyValue> previous_value;
        if (animatable_patch) {
            previous_value = scene.CurrentProperty(*node, entry.prop);
        }

        auto &content = node->EditContent();
        std::erase_if(
            content.gradient_templates,
            [prop = entry.prop](const GradientTemplateRef &item) { return item.target == prop; });

        switch (entry.kind) {
        case PatchKind::InlineGradient:
            if (scene.animation_state_) {
                scene.animation_state_->tracks.erase({node->id.index, entry.prop});
            }
            content.authored.ClearThemeRef(entry.prop);
            content.authored.MarkExplicit(entry.prop);
            content.gradient_templates.push_back(entry.gradient_template);
            Scene::PropertyBinder::AssignGradient(content.style, entry.prop, entry.gradient);
            break;
        case PatchKind::ThemeGradient:
            if (scene.animation_state_) {
                scene.animation_state_->tracks.erase({node->id.index, entry.prop});
            }
            content.authored.SetThemeRef(entry.theme_ref);
            Scene::PropertyBinder::AssignGradient(content.style, entry.prop, entry.gradient);
            break;
        case PatchKind::ThemeValue:
            Scene::PropertyBinder::AssignGradient(content.style, entry.prop, std::nullopt);
            content.authored.SetThemeRef(entry.theme_ref);
            content.authored.SetResolved(entry.prop, entry.literal);
            scene.ApplyCachedProperty(*node, entry.prop, entry.literal);
            break;
        case PatchKind::Literal:
            content.authored.ClearThemeRef(entry.prop);
            Scene::PropertyBinder::AssignGradient(content.style, entry.prop, std::nullopt);
            content.authored.SetAuthored(entry.prop, entry.literal);
            scene.ApplyCachedProperty(*node, entry.prop, entry.literal);
            break;
        case PatchKind::RemountKey:
            return;
        }

        if (previous_value && *previous_value != entry.literal) {
            try {
                (void)scene.RetargetPresentation(*node, entry.prop, *previous_value, entry.literal,
                                                 now);
            } catch (const std::bad_alloc &) {
                if (scene.animation_state_) {
                    scene.animation_state_->tracks.erase({node->id.index, entry.prop});
                }
            }
        }

        if (track_text_motion && !prev_text.empty()) {
            try {
                if (scene.animation_state_->StartTextTransition(
                        scene.theme_, *node, std::move(prev_text), std::move(prev_shaped),
                        prev_shape_dirty, now)) {
                    scene.RecordAnimationSample(now);
                }
            } catch (const std::bad_alloc &) {
                scene.animation_state_->text_transitions.erase(node->id.index);
            }
        } else if (entry.prop == DslProperty::TextMotion && scene.animation_state_ &&
                   node->Content().style.text_motion == contracts::TextMotion::None) {
            scene.animation_state_->text_transitions.erase(node->id.index);
        }

        ++node->revision;
        affected = affected | entry.affects;
        input_affected = input_affected || AffectsInputGeometry(entry.prop, entry.affects);
    }

    void Finalize(std::uint64_t now, Dirty affected, bool input_affected)
    {
        scene.node_records_->Seal();
        if (input_affected) {
            scene.ReconcileInput();
            scene.CancelHiddenAnimations();
            scene.hit_geometry_dirty_ = true;
            scene.input_dirty_ = true;
            scene.input_snapshot_dirty_ = true;
        }
        scene.state_styles_dirty_ = true;
        scene.ResolveStateTargets(now, true);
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

    const std::uint64_t now = AnimationNowNs();
    Dirty affected = Dirty::None;
    bool input_affected = false;

    std::vector<std::pair<contracts::NodeId, std::uint64_t>> remounted;
    for (const auto &entry : resolved) {
        if (entry.kind != PatchKind::RemountKey) {
            continue;
        }
        Node *node = EditNode(entry.node_id);
        if (!node || node->runtime.remount_key == entry.remount_key) {
            continue;
        }
        const std::uint64_t old_key = AnimationState::LifecycleIdentity(*node);
        if (animation_state_) {
            (void)animation_state_->CaptureRemountExitGhost(*this, *node, old_key, now);
            DropAnimationsForNodes({node});
        }
        node->runtime.remount_key = entry.remount_key;
        ++node->revision;
        affected = affected | Dirty::Paint;
        remounted.emplace_back(node->id, AnimationState::LifecycleIdentity(*node));
    }

    for (const auto &entry : resolved) {
        if (entry.kind != PatchKind::RemountKey) {
            applier.CommitOne(entry, now, affected, input_affected);
        }
    }

    if (animation_state_ && !remounted.empty()) {
        bool started = false;
        for (const auto &[id, new_key] : remounted) {
            if (Node *node = EditNode(id)) {
                started |= animation_state_->SpawnRemountEnterTracks(theme_, *node, new_key, now);
            }
        }
        if (started) {
            RecordAnimationSample(now);
        }
    }

    if (Has(affected, Dirty::Layout) && animation_state_) {
        animation_state_->suppress_next_flip = false;
    }

    applier.Finalize(now, affected, input_affected);
    return true;
}

} // namespace prism::runtime
