#include "domain_retention_p.hpp"
#include "prism/runtime/motion_domain_handler.hpp"
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace prism::runtime {
std::uint64_t MotionDefinition::RetainedBytes() const noexcept
{
    using namespace retained_detail;
    auto bytes = sizeof(MotionDefinition) + Text(id_) + Text(origin_.uri) + Motion(value_);
    if (extends_id_) {
        bytes += Text(*extends_id_);
    }
    if (root_) {
        bytes += shared_bytes + BoundDomainRetainedBytes(*root_);
    }
    return bytes;
}

const std::string &MotionDefinition::Id() const noexcept
{
    return id_;
}

const std::optional<std::string> &MotionDefinition::ExtendsId() const noexcept
{
    return extends_id_;
}

BoundDomainLease MotionDefinition::Root() const
{
    return root_;
}

const SourceOrigin &MotionDefinition::Origin() const noexcept
{
    return origin_;
}

const contracts::MotionSet &MotionDefinition::Value() const
{
    return value_;
}

namespace {
using Role = DomainFieldRole;
using Strategy = DomainStrategy;

constexpr std::size_t kMaxTimingTemplates = 128;

const PropertyValue &Scalar(const BoundDomain &node, Role role)
{
    return std::get<PropertyValue>(node.fields.at(role).value);
}

std::string_view TextView(const BoundDomain &node, Role role)
{
    return std::get<std::string>(Scalar(node, role));
}

std::optional<std::string_view> OptionalTextView(const BoundDomain &node, Role role)
{
    const auto it = node.fields.find(role);
    if (it == node.fields.end()) {
        return std::nullopt;
    }
    return std::get<std::string>(std::get<PropertyValue>(it->second.value));
}

double NumberValue(const BoundDomain &node, Role role)
{
    return std::get<double>(Scalar(node, role));
}

std::optional<double> OptionalNumber(const BoundDomain &node, Role role)
{
    const auto it = node.fields.find(role);
    if (it == node.fields.end()) {
        return std::nullopt;
    }
    return std::get<double>(std::get<PropertyValue>(it->second.value));
}

std::optional<bool> OptionalBool(const BoundDomain &node, Role role)
{
    const auto it = node.fields.find(role);
    if (it == node.fields.end()) {
        return std::nullopt;
    }
    return std::get<bool>(std::get<PropertyValue>(it->second.value));
}

[[noreturn]] void Error(const SourceOrigin &origin, SourceSpan span, std::string message)
{
    throw DomainBindingError(origin, span, std::move(message));
}

std::string_view CheckedNameView(const BoundDomain &node, Role role, const SourceOrigin &origin)
{
    const auto name = TextView(node, role);
    if (!contracts::ValidMotionName(name)) {
        Error(origin, node.fields.at(role).span, "Invalid motion name: " + std::string(name));
    }
    return name;
}

std::uint32_t IntegerMs(const BoundDomain &node, Role role, double max_val,
                        const SourceOrigin &origin, std::uint32_t fallback, bool required)
{
    const auto raw = OptionalNumber(node, role);
    if (!raw) {
        if (required) {
            Error(origin, node.span, "Missing integer millisecond duration");
        }
        return fallback;
    }
    if (!std::isfinite(*raw) || *raw < 0.0 || *raw > max_val || std::trunc(*raw) != *raw) {
        Error(origin, node.fields.at(role).span, "Motion millisecond field requires an integer");
    }
    return static_cast<std::uint32_t>(*raw);
}

contracts::MotionTransition ParseTiming(const BoundDomain &node, const SourceOrigin &origin)
{
    contracts::MotionTransition out;
    out.name = std::string(CheckedNameView(node, Role::Name, origin));
    out.kind = contracts::MotionKind::Duration;
    out.duration_ms = IntegerMs(node, Role::DurationMs, 10000.0, origin, 0, true);
    out.delay_ms = IntegerMs(node, Role::DelayMs, 5000.0, origin, 0, false);

    const auto easing_text = TextView(node, Role::Easing);
    const auto parsed = contracts::ParseEasingSpec(easing_text);
    if (!parsed) {
        Error(origin, node.fields.at(Role::Easing).span,
              "Unsupported easing specification: " + std::string(easing_text));
    }
    out.easing = parsed->easing;
    out.bezier = parsed->bezier;
    return out;
}

contracts::MotionTransition ParseSpring(const BoundDomain &node, const SourceOrigin &origin)
{
    contracts::MotionTransition out;
    out.name = std::string(CheckedNameView(node, Role::Name, origin));
    out.kind = contracts::MotionKind::Spring;
    out.response_ms = NumberValue(node, Role::ResponseMs);
    out.damping_ratio = NumberValue(node, Role::DampingRatio);
    out.delay_ms = IntegerMs(node, Role::DelayMs, 5000.0, origin, 0, false);
    out.max_duration_ms = IntegerMs(node, Role::MaxDurationMs, 15000.0, origin, 3000, false);
    if (out.max_duration_ms < 50) {
        Error(origin, node.fields.at(Role::MaxDurationMs).span,
              "Spring maxDurationMs must be at least 50ms");
    }
    return out;
}

contracts::MotionPose2D ParsePose(const BoundDomain &node)
{
    return {NumberValue(node, Role::TranslateX), NumberValue(node, Role::TranslateY),
            NumberValue(node, Role::Scale),      NumberValue(node, Role::OriginX),
            NumberValue(node, Role::OriginY),    NumberValue(node, Role::Opacity)};
}

contracts::MotionChoreography ParseChoreography(const BoundDomain &node, const SourceOrigin &origin)
{
    contracts::MotionChoreography result;
    result.name = std::string(CheckedNameView(node, Role::Name, origin));

    std::set<Strategy> roles;
    for (const auto &child : node.children) {
        if (!roles.insert(child.strategy).second) {
            Error(origin, child.span, "Duplicate choreography pose or projection role");
        }
        switch (child.strategy) {
        case Strategy::MotionEnterPose:
            result.enter_pose = ParsePose(child);
            break;
        case Strategy::MotionBackgroundPose:
            result.background_pose = ParsePose(child);
            break;
        case Strategy::MotionProjection:
            result.projection = contracts::MotionProjection3D{NumberValue(child, Role::RotateX),
                                                              NumberValue(child, Role::Distance)};
            break;
        default:
            Error(origin, child.span, "Invalid choreography child role");
        }
    }
    if (!roles.contains(Strategy::MotionEnterPose)) {
        Error(origin, node.span, "Choreography requires an EnterPose declaration");
    }
    try {
        contracts::ValidateMotionChoreography(result);
    } catch (const std::invalid_argument &error) {
        Error(origin, node.span, error.what());
    }
    return result;
}

struct TransitionBinding {
    std::string_view timing_name;
    const SourceOrigin *origin{};
    SourceSpan span{};
};

void ValidateDerivedLayerOnly(const BoundDomain &root, const SourceOrigin &origin)
{
    std::set<std::string_view> timings;
    std::set<std::string_view> transitions;
    std::set<std::string_view> choreographies;

    for (const auto &node : root.children) {
        switch (node.strategy) {
        case Strategy::MotionTiming: {
            const auto name = CheckedNameView(node, Role::Name, origin);
            if (!timings.insert(name).second) {
                Error(origin, node.span, "Duplicate motion timing or spring: " + std::string(name));
            }
            (void)ParseTiming(node, origin);
            break;
        }
        case Strategy::MotionSpring: {
            const auto name = CheckedNameView(node, Role::Name, origin);
            if (!timings.insert(name).second) {
                Error(origin, node.span, "Duplicate motion timing or spring: " + std::string(name));
            }
            (void)ParseSpring(node, origin);
            break;
        }
        case Strategy::MotionTransition: {
            const auto name = CheckedNameView(node, Role::Name, origin);
            (void)CheckedNameView(node, Role::Timing, origin);
            if (!transitions.insert(name).second) {
                Error(origin, node.span, "Duplicate motion transition: " + std::string(name));
            }
            break;
        }
        case Strategy::MotionChoreography: {
            const auto name = CheckedNameView(node, Role::Name, origin);
            if (!choreographies.insert(name).second) {
                Error(origin, node.span, "Duplicate motion choreography: " + std::string(name));
            }
            (void)ParseChoreography(node, origin);
            break;
        }
        default:
            Error(origin, node.span, "Invalid motion declaration");
        }
    }
}

} // namespace

MotionDomainHandler::MotionDomainHandler(SourceOrigin origin) : origin_(std::move(origin))
{
}

MotionDefinition MotionDomainHandler::Lower(BoundDomainLease root, CatalogLease catalog) const
{
    if (!root || !catalog || root->strategy != Strategy::MotionSet) {
        Error(origin_, root ? root->span : SourceSpan{}, "Expected a registered MotionSet root");
    }

    MotionDefinition definition;
    definition.root_ = std::move(root);
    definition.catalog_ = std::move(catalog);
    definition.origin_ = origin_;
    definition.id_ = std::string(CheckedNameView(*definition.root_, Role::Id, origin_));
    if (definition.id_.find('.') != std::string::npos) {
        Error(origin_, definition.root_->span, "Motion package ID cannot contain dots");
    }

    if (const auto ext = OptionalTextView(*definition.root_, Role::Extends)) {
        if (!contracts::ValidMotionName(*ext) || ext->find('.') != std::string_view::npos ||
            *ext == definition.id_) {
            Error(origin_, definition.root_->span,
                  "Invalid motion extends target: " + std::string(*ext));
        }
        definition.extends_id_ = std::string(*ext);
    }

    if (!definition.extends_id_) {
        const std::array<const MotionDefinition *, 1> single{&definition};
        definition.value_ = CompileChain(single);
    } else {
        ValidateDerivedLayerOnly(*definition.root_, origin_);
    }
    return definition;
}

contracts::MotionSet
MotionDomainHandler::CompileChain(std::span<const MotionDefinition *const> chain) const
{
    if (chain.empty()) {
        Error(origin_, {}, "Motion inheritance chain is empty");
    }
    if (chain.size() > 8) {
        Error(origin_, {}, "Motion inheritance depth exceeded");
    }

    for (std::size_t i = 0; i < chain.size(); ++i) {
        const auto *def = chain[i];
        if (!def || !def->Root()) {
            Error(origin_, {}, "Motion definition in chain is not prepared");
        }
        if (i == 0 && def->ExtendsId()) {
            Error(def->Origin(), def->Root()->span,
                  "Root MotionSet in chain cannot require another base");
        }
        if (i > 0 && (!def->ExtendsId() || *def->ExtendsId() != chain[i - 1]->Id())) {
            Error(def->Origin(), def->Root()->span,
                  "Broken motion inheritance chain: " + def->Id());
        }
    }

    const auto &leaf = *chain.back();
    contracts::MotionSet out;
    out.id = leaf.Id();

    std::map<std::string_view, contracts::MotionTransition> timings;
    std::map<std::string_view, TransitionBinding> bindings;
    std::map<std::string_view, contracts::MotionChoreography> choreographies;
    bool explicit_phase_speed = false;

    for (const auto *def : chain) {
        const auto &root = *def->Root();
        const auto &origin = def->Origin();
        if (const auto reduced = OptionalBool(root, Role::ReducedMotion)) {
            out.reduced_motion = *reduced;
            if (*reduced) {
                explicit_phase_speed = false;
            }
        }
        if (const auto speed = OptionalNumber(root, Role::HighlightPhaseSpeed)) {
            out.highlight_phase_speed = *speed;
            explicit_phase_speed = true;
        }

        std::set<std::string_view> layer_timings;
        std::set<std::string_view> layer_transitions;
        std::set<std::string_view> layer_choreographies;

        for (const auto &node : root.children) {
            switch (node.strategy) {
            case Strategy::MotionTiming: {
                const auto name = CheckedNameView(node, Role::Name, origin);
                if (!layer_timings.insert(name).second) {
                    Error(origin, node.span,
                          "Duplicate motion timing or spring: " + std::string(name));
                }
                timings.insert_or_assign(name, ParseTiming(node, origin));
                break;
            }
            case Strategy::MotionSpring: {
                const auto name = CheckedNameView(node, Role::Name, origin);
                if (!layer_timings.insert(name).second) {
                    Error(origin, node.span,
                          "Duplicate motion timing or spring: " + std::string(name));
                }
                timings.insert_or_assign(name, ParseSpring(node, origin));
                break;
            }
            case Strategy::MotionTransition: {
                const auto name = CheckedNameView(node, Role::Name, origin);
                const auto timing = CheckedNameView(node, Role::Timing, origin);
                if (!layer_transitions.insert(name).second) {
                    Error(origin, node.span, "Duplicate motion transition: " + std::string(name));
                }
                bindings.insert_or_assign(
                    name, TransitionBinding{timing, &origin, node.fields.at(Role::Timing).span});
                break;
            }
            case Strategy::MotionChoreography: {
                const auto name = CheckedNameView(node, Role::Name, origin);
                if (!layer_choreographies.insert(name).second) {
                    Error(origin, node.span, "Duplicate motion choreography: " + std::string(name));
                }
                choreographies.insert_or_assign(name, ParseChoreography(node, origin));
                break;
            }
            default:
                Error(origin, node.span, "Invalid motion declaration");
            }
        }
    }

    if (timings.size() > kMaxTimingTemplates ||
        bindings.size() > contracts::kMaxMotionTransitions ||
        choreographies.size() > contracts::kMaxMotionChoreographies) {
        Error(leaf.Origin(), leaf.Root()->span, "MotionSet capacity exceeded");
    }

    out.transitions.reserve(bindings.size());
    for (const auto &[name, binding] : bindings) {
        const auto found = timings.find(binding.timing_name);
        if (found == timings.end()) {
            Error(*binding.origin, binding.span,
                  "Unknown motion timing: " + std::string(binding.timing_name));
        }
        auto entry = found->second;
        entry.name = std::string(name);
        out.transitions.push_back(std::move(entry));
    }

    out.choreographies.reserve(choreographies.size());
    for (auto &[name, choreo] : choreographies) {
        (void)name;
        out.choreographies.push_back(std::move(choreo));
    }

    if (out.reduced_motion || (contracts::IsReducedMotion(out) && !explicit_phase_speed)) {
        out.highlight_phase_speed = 0.0;
    }

    try {
        contracts::ValidateMotion(out);
    } catch (const std::invalid_argument &error) {
        Error(leaf.Origin(), leaf.Root()->span, error.what());
    }
    return out;
}

} // namespace prism::runtime
