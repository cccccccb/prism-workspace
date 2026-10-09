#include "prism/runtime/geometry_binder.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace prism::runtime {
contracts::LogicalPoint GeometryBinder::Point(const Fields &fields, GeometryFieldRole x,
                                              GeometryFieldRole y) const
{
    return {std::get<double>(std::get<PropertyValue>(fields.at(x).value)),
            std::get<double>(std::get<PropertyValue>(fields.at(y).value))};
}

ContourNumber GeometryBinder::Number(const Fields &fields, GeometryFieldRole role) const
{
    const auto &value = fields.at(role).value;
    if (const auto *theme = std::get_if<BoundThemeValue>(&value)) {
        return ContourThemeNumber{theme->name};
    }
    return std::get<double>(std::get<PropertyValue>(value));
}

contracts::Contour GeometryBinder::Path(const SyntaxNode &node,
                                        GeometryValueResolver &resolver) const
{
    if (node.children.empty()) {
        errors_.Error(node.span, node.line, "Contour requires an initial Move and path segments");
    }
    if (node.children.size() - 1 > contracts::ContourVertexLimit) {
        errors_.Error(node.span, node.line, "Contour path segment count exceeds 256");
    }
    contracts::ContourPath path;
    for (std::size_t i = 0; i < node.children.size(); ++i) {
        const auto &command = node.children[i];
        resolver.Enter(command, 1);
        const auto &descriptor = Descriptor(command, resolver);
        if (!command.children.empty()) {
            errors_.Error(command.children.front().span, command.children.front().line,
                          command.name + " cannot have children");
        }
        if (!i && descriptor.strategy != GeometryStrategy::Move) {
            errors_.Error(command.span, command.line, "Contour must start with Move");
        }
        if (i && descriptor.strategy == GeometryStrategy::Move) {
            errors_.Error(command.span, command.line, "Contour requires exactly one initial Move");
        }
        if (descriptor.strategy != GeometryStrategy::Move &&
            descriptor.strategy != GeometryStrategy::Line &&
            descriptor.strategy != GeometryStrategy::Cubic) {
            errors_.Error(command.span, command.line,
                          "unsupported Contour command: " + command.name);
        }
        const auto fields = BindFields(descriptor, command, resolver);
        switch (descriptor.strategy) {
        case GeometryStrategy::Move:
            path.start = Point(fields);
            break;
        case GeometryStrategy::Line:
            path.segments.push_back(contracts::ContourLine{Point(fields)});
            break;
        case GeometryStrategy::Cubic:
            path.segments.push_back(contracts::ContourCubic{
                Point(fields, GeometryFieldRole::Control1X, GeometryFieldRole::Control1Y),
                Point(fields, GeometryFieldRole::Control2X, GeometryFieldRole::Control2Y),
                Point(fields)});
            break;
        default:
            break;
        }
    }
    try {
        return contracts::PrepareContour(path);
    } catch (const std::invalid_argument &error) {
        errors_.Error(node.span, node.line,
                      "Invalid Contour geometry: " + std::string(error.what()));
    }
}

AttachedPanelRecipe GeometryBinder::Panel(const GeometryDescriptor &descriptor,
                                          const SyntaxNode &node, GeometryValueResolver &resolver,
                                          std::string_view selector) const
{
    if (!node.children.empty()) {
        errors_.Error(node.children.front().span, node.children.front().line,
                      "Contour recipe cannot have children");
    }
    const auto fields = BindFields(descriptor, node, resolver, selector);
    using Role = GeometryFieldRole;
    return {Number(fields, Role::Radius),
            Number(fields, Role::NeckWidth),
            Number(fields, Role::NeckHeight),
            ContourFallback::Detached,
            static_cast<contracts::PanelNeckShape>(*fields.at(Role::NeckShape).code),
            Bounds(descriptor, Role::Radius),
            Bounds(descriptor, Role::NeckWidth),
            Bounds(descriptor, Role::NeckHeight)};
}

ContourNumberBounds GeometryBinder::Bounds(const GeometryDescriptor &descriptor,
                                           GeometryFieldRole role) const
{
    const auto field = std::find_if(descriptor.fields.begin(), descriptor.fields.end(),
                                    [role](const auto &item) { return item.role == role; });
    const auto &a = field->contract;
    if (field->value_type) {
        const auto &b = catalog_->FindValueType(*field->value_type)->contract;
        return {std::max(a.min_value, b.min_value), std::min(a.max_value, b.max_value),
                a.allow_zero && b.allow_zero};
    }
    return {a.min_value, a.max_value, a.allow_zero};
}

BoundGeometry GeometryBinder::Bind(TypeId owner, const SyntaxNode &node,
                                   GeometryValueResolver &resolver)
{
    resolver.Enter(node, 0);
    const auto &descriptor = Descriptor(node, resolver);
    const auto *type = catalog_->FindType(owner);
    if (!type || descriptor.strategy != GeometryStrategy::Contour) {
        errors_.Error(node.span, node.line, "Contour must be a child geometry declaration");
    }
    if (std::find(descriptor.kinds.begin(), descriptor.kinds.end(), type->kind) ==
        descriptor.kinds.end()) {
        errors_.Error(node.span, node.line, "Contour is not supported on " + type->name);
    }
    if (written_) {
        errors_.Error(node.span, node.line, "duplicate Contour geometry declaration");
    }
    BoundGeometry result{descriptor.key, {}, contracts::Contour{}, node.span};
    if (const auto *recipe = SelectRecipe(descriptor, node, resolver)) {
        if (std::find(recipe->kinds.begin(), recipe->kinds.end(), type->kind) ==
            recipe->kinds.end()) {
            errors_.Error(node.span, node.line,
                          "Contour recipe is only supported on Popup or Menu");
        }
        const auto selector =
            std::find_if(descriptor.fields.begin(), descriptor.fields.end(),
                         [](const auto &field) { return field.role == GeometryFieldRole::Recipe; });
        result.recipe = recipe->key;
        result.value = Panel(*recipe, node, resolver, selector->name);
    } else {
        BindFields(descriptor, node, resolver);
        result.value = Path(node, resolver);
    }
    written_ = true;
    return result;
}

void GeometryBinder::CheckUsage(bool generated_parts, bool window_material, SourceSpan span) const
{
    if (generated_parts) {
        errors_.Error(span, static_cast<int>(span.begin.line),
                      "Contour is unsupported on generated Slider/ScrollView Visual parts");
    }
    if (window_material) {
        errors_.Error(span, static_cast<int>(span.begin.line),
                      "Contour cannot use the compositor window material");
    }
}
} // namespace prism::runtime
