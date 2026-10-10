#include "domain_retention_p.hpp"
#include "prism/runtime/motion_domain_handler.hpp"
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace prism::runtime {
std::uint64_t MotionDefinition::RetainedBytes() const noexcept
{
    return sizeof(MotionDefinition) + retained_detail::Motion(value_) +
           (root_ ? retained_detail::shared_bytes + BoundDomainRetainedBytes(*root_) : 0);
}

namespace {
using Role = DomainFieldRole;
using Strategy = DomainStrategy;

const PropertyValue &Scalar(const BoundDomain &node, Role role)
{
    return std::get<PropertyValue>(node.fields.at(role).value);
}

std::string Text(const BoundDomain &node, Role role)
{
    return std::get<std::string>(Scalar(node, role));
}

double Number(const BoundDomain &node, Role role)
{
    return std::get<double>(Scalar(node, role));
}

[[noreturn]] void Error(const SourceOrigin &origin, SourceSpan span, std::string message)
{
    throw DomainBindingError(origin, span, std::move(message));
}

std::string Name(const BoundDomain &node, Role role, const SourceOrigin &origin)
{
    auto name = Text(node, role);
    if (!contracts::ValidMotionName(name)) {
        Error(origin, node.fields.at(role).span, "Invalid motion name: " + name);
    }
    return name;
}

contracts::MotionTransition Timing(const BoundDomain &node, const SourceOrigin &origin)
{
    const auto duration = Number(node, Role::DurationMs);
    if (!std::isfinite(duration) || duration < 0 || duration > 10000 ||
        std::trunc(duration) != duration) {
        Error(origin, node.fields.at(Role::DurationMs).span,
              "Motion duration requires integer milliseconds");
    }
    return {Name(node, Role::Name, origin), static_cast<std::uint32_t>(duration),
            static_cast<contracts::MotionEasing>(node.fields.at(Role::Easing).code.value())};
}

contracts::MotionPose2D Pose(const BoundDomain &node)
{
    return {Number(node, Role::TranslateX), Number(node, Role::TranslateY),
            Number(node, Role::Scale),      Number(node, Role::OriginX),
            Number(node, Role::OriginY),    Number(node, Role::Opacity)};
}

contracts::TaskMotionGeometry Geometry(const BoundDomain &node, const SourceOrigin &origin)
{
    contracts::TaskMotionGeometry result;
    std::set<Strategy> roles;
    for (const auto &child : node.children) {
        if (!roles.insert(child.strategy).second) {
            Error(origin, child.span, "Duplicate task presentation role");
        }
        switch (child.strategy) {
        case Strategy::MotionPanelHidden:
            result.panel_hidden = Pose(child);
            break;
        case Strategy::MotionOwnerOpen:
            result.owner_open = Pose(child);
            break;
        case Strategy::MotionPanelProjection:
            result.panel_projection = {Number(child, Role::RotateX), Number(child, Role::Distance)};
            break;
        default:
            Error(origin, child.span, "Invalid task presentation role");
        }
    }
    if (!roles.contains(Strategy::MotionPanelHidden) ||
        !roles.contains(Strategy::MotionOwnerOpen) ||
        !roles.contains(Strategy::MotionPanelProjection)) {
        Error(origin, node.span, "Task presentation requires hidden, owner and projection roles");
    }
    try {
        contracts::ValidateTaskMotionGeometry(result);
    } catch (const std::invalid_argument &error) {
        Error(origin, node.span, error.what());
    }
    return result;
}
} // namespace

BoundDomainLease MotionDefinition::Root() const
{
    return root_;
}

const contracts::MotionSet &MotionDefinition::Value() const
{
    return value_;
}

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
    auto &out = definition.value_;
    out.id = Name(*definition.root_, Role::Id, origin_);
    if (out.id.find('.') != out.id.npos) {
        Error(origin_, definition.root_->span, "Motion package ID cannot contain dots");
    }

    std::map<std::string, contracts::MotionTransition> timings;
    for (const auto &node : definition.root_->children) {
        switch (node.strategy) {
        case Strategy::MotionTiming: {
            auto timing = Timing(node, origin_);
            if (timings.size() >= 64 || !timings.emplace(timing.name, timing).second) {
                Error(origin_, node.span, "Duplicate or excessive motion timings");
            }
            break;
        }
        case Strategy::MotionTaskPresentation:
            if (out.task_geometry) {
                Error(origin_, node.span, "Duplicate task presentation");
            }
            out.task_geometry = Geometry(node, origin_);
            break;
        case Strategy::MotionTransition:
            break;
        default:
            Error(origin_, node.span, "Invalid motion declaration");
        }
    }

    std::set<std::string> names;
    for (const auto &node : definition.root_->children) {
        if (node.strategy != Strategy::MotionTransition) {
            continue;
        }
        const auto timing = Name(node, Role::Timing, origin_);
        const auto found = timings.find(timing);
        if (found == timings.end()) {
            Error(origin_, node.fields.at(Role::Timing).span, "Unknown motion timing: " + timing);
        }
        auto entry = found->second;
        entry.name = Name(node, Role::Name, origin_);
        if (out.transitions.size() >= 64 || !names.insert(entry.name).second) {
            Error(origin_, node.span, "Duplicate or excessive motion transitions");
        }
        out.transitions.push_back(std::move(entry));
    }
    try {
        contracts::ValidateMotion(out);
    } catch (const std::invalid_argument &error) {
        Error(origin_, definition.root_->span, error.what());
    }
    return definition;
}
} // namespace prism::runtime
