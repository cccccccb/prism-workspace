#include "prism/runtime/dsl_frontend.hpp"
#include "dsl_tooltip_p.hpp"
#include "prepared_component_p.hpp"
#include "prism/compiler/error.hpp"
#include "prism/contracts/motion.hpp"
#include "prism/runtime/dsl_schema.hpp"
#include "prism/runtime/dsl_syntax.hpp"
#include "prism/runtime/extension_binder.hpp"
#include "prism/runtime/geometry_binder.hpp"
#include "prism/runtime/node_property_contract.hpp"
#include "prism/runtime/property_binder.hpp"
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace prism::runtime {
namespace {
constexpr std::size_t max_source_bytes = 1024 * 1024;
constexpr std::size_t max_expanded_nodes = 8192;

bool HasPreparedProperty(const PreparedNode &node, DslProperty property)
{
    return std::any_of(node.properties.begin(), node.properties.end(),
                       [property](const PreparedPropertyAssignment &item) {
                           return item.id == property;
                       }) ||
           std::any_of(
               node.bindings.begin(), node.bindings.end(),
               [property](const PropertyBinding &binding) { return binding.target == property; }) ||
           std::any_of(node.theme_refs.begin(), node.theme_refs.end(),
                       [property](const ThemeRef &ref) { return ref.target == property; });
}

class ComponentCompiler {
public:
    ComponentCompiler(const ComponentSource &source, CatalogLease catalog)
        : source_(source), catalog_(*catalog), binder_(catalog, source),
          catalog_lease_(std::move(catalog))
    {
    }

    PreparedNode Convert(const SyntaxNode &node, bool root = true, bool visual = false,
                         bool target = false)
    {
        AddNode(node.line);
        if (const auto *geometry = catalog_.FindGeometry(node.name)) {
            Error(node.line, geometry->strategy == GeometryStrategy::Contour
                                 ? "Contour must be a child geometry declaration"
                                 : "Contour commands are only allowed inside Contour");
        }
        const auto *component = catalog_.FindType(node.name);
        if (!component) {
            Error(node.line, "unsupported client DSL component: " + node.name);
        }
        if (component->lowering != TypeLowering::Native) {
            Error(node.line, "Compile-time content requires module expansion");
        }
        const bool has_children = std::any_of(
            node.children.begin(), node.children.end(), [this](const SyntaxNode &child) {
                const auto *geometry = catalog_.FindGeometry(child.name);
                return !geometry || geometry->strategy != GeometryStrategy::Contour;
            });
        if (!component->allows_children && has_children) {
            Error(node.line, node.name + " cannot have children");
        }
        if (component->kind == Kind::Visual && root) {
            Error(node.line, "Visual cannot be a component root");
        }
        if (IsInteractionOwner(component->kind)) {
            if (visual) {
                Error(node.line, "Visual subtree cannot contain InteractionTarget");
            }
            target = true;
        }
        visual = visual || component->kind == Kind::Visual;

        PreparedNode out;
        out.kind = component->kind;
        out.allowed_properties = component->allowed_properties;
        out.line = node.line;
        out.property_contract = Contract(*component);
        PropertyWriteSet seen;
        AssignArguments(out, seen, *component, node);
        AssignModifiers(out, seen, *component, node);
        binder_.CheckRequired(catalog_.Identity(component->key), seen, node.span, node.line);
        AssignDefaults(out, seen, *component, node);
        GeometryBinder geometry(catalog_lease_, source_);
        LiteralGeometryValues values(catalog_lease_);
        for (const auto &child : node.children) {
            const auto *descriptor = catalog_.FindGeometry(child.name);
            if (!descriptor || descriptor->strategy != GeometryStrategy::Contour) {
                continue;
            }
            auto bound = geometry.Bind(catalog_.Identity(component->key), child, values);
            if (const auto *contour = std::get_if<contracts::Contour>(&bound.value)) {
                out.contour = *contour;
            } else {
                out.contour_recipe = std::get<AttachedPanelRecipe>(std::move(bound.value));
            }
        }
        if (out.contour || out.contour_recipe) {
            const bool generated = HasPreparedProperty(out, DslProperty::SliderPart) ||
                                   HasPreparedProperty(out, DslProperty::ScrollPart);
            const bool window_material =
                std::any_of(out.properties.begin(), out.properties.end(), [](const auto &property) {
                    return property.id == DslProperty::Material &&
                           std::get<std::string>(property.value) == "window";
                });
            geometry.CheckUsage(generated, window_material, node.span);
        }

        ValidatePresentation(out, visual, target);
        CountEffects(out);

        for (const auto &child : node.children) {
            const auto *descriptor = catalog_.FindGeometry(child.name);
            if (!descriptor || descriptor->strategy != GeometryStrategy::Contour) {
                out.children.push_back(Convert(child, false, visual, target));
            }
        }
        if (component->label_type) {
            CreateLabel(out, *catalog_.FindType(*component->label_type));
        }
        return out;
    }

    std::vector<PreparedImage> TakeImages()
    {
        return std::move(images_);
    }

    std::size_t NodeCount() const
    {
        return node_count_;
    }

private:
    [[noreturn]] void Error(int line, std::string message) const
    {
        throw LoadFailure({LoadStage::Semantic, source_, line, std::move(message)});
    }

    void AddNode(int line)
    {
        if (++node_count_ > max_expanded_nodes) {
            Error(line, "expanded component count exceeds limit of 8192");
        }
    }

    ImageReference Image(std::string uri, int line)
    {
        if (uri.empty()) {
            Error(line, "Image requires a non-empty URI");
        }
        if (const auto found = image_keys_.find(uri); found != image_keys_.end()) {
            return {found->second};
        }
        const auto key = images_.size();
        image_keys_.emplace(uri, key);
        images_.push_back({std::move(uri), line});
        return {key};
    }

    std::shared_ptr<const NodePropertyContract> Contract(const TypeDescriptor &type)
    {
        const auto id = catalog_.Identity(type.key);
        auto &contract = contracts_[id];
        if (!contract) {
            contract = std::make_shared<const NodePropertyContract>(catalog_lease_, id);
        }
        return contract;
    }

    void Apply(PreparedNode &out, BoundProperty bound, int line)
    {
        const auto &spec = binder_.Descriptor(bound.property);
        if (!bound.property.native_slot) {
            Error(line, "property has no runtime lowering: " + spec.name);
        }
        const auto slot = *bound.property.native_slot;
        if (auto *model = std::get_if<BoundModelValue>(&bound.value)) {
            out.bindings.push_back({std::move(model->name), slot});
            return;
        }
        if (auto *theme = std::get_if<BoundThemeValue>(&bound.value)) {
            out.theme_refs.push_back({std::move(theme->name), slot});
            return;
        }
        auto &value = std::get<PropertyValue>(bound.value);
        if (spec.stored_type == StoredValueType::Resource) {
            out.properties.push_back({slot, Image(std::get<std::string>(value), line)});
        } else if (auto *number = std::get_if<double>(&value)) {
            out.properties.push_back({slot, *number});
        } else if (auto *color = std::get_if<contracts::Color>(&value)) {
            out.properties.push_back({slot, *color});
        } else if (auto *boolean = std::get_if<bool>(&value)) {
            out.properties.push_back({slot, *boolean});
        } else if (auto *text = std::get_if<std::string>(&value)) {
            out.properties.push_back({slot, std::move(*text)});
        }
    }

    void AssignProperty(PreparedNode &out, PropertyWriteSet &seen, const PropertyRef &property,
                        const SyntaxValue &value, int line)
    {
        if (!seen.Insert(property)) {
            binder_.Error(value.span, line,
                          "duplicate property: " + binder_.Descriptor(property).name);
        }
        Apply(out, binder_.Bind(property, value, line), line);
    }

    void AssignArguments(PreparedNode &out, PropertyWriteSet &seen, const TypeDescriptor &component,
                         const SyntaxNode &node)
    {
        std::size_t positional = 0;
        const auto owner = catalog_.Identity(component.key);
        for (const auto &argument : node.arguments) {
            const auto property =
                argument.name.empty()
                    ? binder_.Positional(owner, positional++, argument.span, argument.line)
                    : binder_.Resolve(owner, argument.name, argument.span, argument.line);
            AssignProperty(out, seen, property, argument.value, argument.line);
        }
    }

    void AssignDefaults(PreparedNode &out, const PropertyWriteSet &seen,
                        const TypeDescriptor &component, const SyntaxNode &node)
    {
        const auto owner = catalog_.Identity(component.key);
        for (const auto &key : component.properties) {
            const auto ref = binder_.Resolve(owner, key, node.span, node.line);
            const auto &property = binder_.Descriptor(ref);
            if (seen.Contains(ref)) {
                continue;
            }
            if (property.default_value) {
                Apply(out, binder_.Literal(ref, *property.default_value, node.span, node.line),
                      node.line);
            } else if (ref.native_slot == DslProperty::Spacing && component.default_spacing > 0) {
                Apply(out, binder_.Literal(ref, component.default_spacing, node.span, node.line),
                      node.line);
            }
        }
    }

    void AssignModifiers(PreparedNode &out, PropertyWriteSet &seen, const TypeDescriptor &component,
                         const SyntaxNode &node)
    {
        const auto owner = catalog_.Identity(component.key);
        ExtensionBinder extensions(catalog_lease_, source_);
        LiteralExtensionValues values;
        for (const auto &modifier : node.modifiers) {
            if (const auto *extension = catalog_.FindExtension(modifier.name)) {
                AssignExtension(out, extensions.Bind(owner, extension->key, modifier, values),
                                extensions, modifier);
                continue;
            }
            if (!catalog_.FindProperty(owner, modifier.name) &&
                !catalog_.FindProperty(modifier.name)) {
                Error(modifier.line, "unsupported client DSL modifier: " + modifier.name);
            }
            const auto ref = binder_.Resolve(owner, modifier.name, modifier.span, modifier.line);
            if (modifier.arguments.empty()) {
                const auto value = binder_.ModifierDefault(ref);
                if (!value) {
                    Error(modifier.line,
                          "modifier requires one positional value: " + modifier.name);
                }
                if (!seen.Insert(ref)) {
                    binder_.Error(modifier.span, modifier.line,
                                  "duplicate property: " + modifier.name);
                }
                Apply(out, binder_.Literal(ref, *value, modifier.span, modifier.line),
                      modifier.line);
                continue;
            }
            if (modifier.arguments.size() != 1 || !modifier.arguments.front().name.empty()) {
                Error(modifier.line, "modifier requires one positional value: " + modifier.name);
            }
            AssignProperty(out, seen, ref, modifier.arguments.front().value, modifier.line);
        }
    }

    void AssignExtension(PreparedNode &out, const BoundExtension &extension,
                         ExtensionBinder &extensions, const SyntaxModifier &modifier)
    {
        if (const auto *state = std::get_if<BoundStateExtension>(&extension.value)) {
            StateRule rule{state->condition, {}, {}};
            std::vector<PropertyRef> references;
            for (const auto &input : state->properties) {
                const auto &argument = *input.argument;
                if (std::holds_alternative<BindingValue>(argument.value.data)) {
                    binder_.Error(argument.value.span, argument.line,
                                  "state values require literals or theme references");
                }
                const auto bound = binder_.Bind(input.property, argument.value, argument.line);
                if (const auto *theme = std::get_if<BoundThemeValue>(&bound.value)) {
                    rule.theme_refs.push_back({theme->name, *input.property.native_slot});
                } else if (const auto *value = std::get_if<PropertyValue>(&bound.value)) {
                    if (!std::holds_alternative<double>(*value) &&
                        !std::holds_alternative<contracts::Color>(*value)) {
                        binder_.Error(argument.value.span, argument.line,
                                      "state values require numeric or color values");
                    }
                    rule.properties.push_back({*input.property.native_slot, *value});
                } else {
                    binder_.Error(argument.value.span, argument.line,
                                  "state values require literals or theme references");
                }
                references.push_back(input.property);
            }
            extensions.ClaimState(state->condition, references, modifier.span);
            out.state_rules.push_back(std::move(rule));
        } else if (const auto *transition =
                       std::get_if<BoundTransitionExtension>(&extension.value)) {
            extensions.ClaimTransition(transition->property, modifier.span);
            out.transitions.push_back(transition->spec);
        } else {
            extensions.ClaimGesture(modifier.span);
            out.gesture = std::get<GestureSpec>(extension.value);
        }
    }

    void ValidatePresentation(const PreparedNode &node, bool visual, bool target)
    {
        if (!node.state_rules.empty()) {
            if (!target) {
                Error(node.line, "state requires an enclosing InteractionTarget");
            }
            if (node.kind != Kind::Visual) {
                for (const auto &rule : node.state_rules) {
                    for (const auto &assignment : rule.properties) {
                        if (ui::MetaOf(assignment.id).Has(ui::PropFlags::VisualOnlyTransform)) {
                            Error(node.line, "transform state properties require Visual");
                        }
                    }
                    for (const auto &ref : rule.theme_refs) {
                        if (ui::MetaOf(ref.target).Has(ui::PropFlags::VisualOnlyTransform)) {
                            Error(node.line, "transform state properties require Visual");
                        }
                    }
                }
            }
        }
        if (!visual) {
            return;
        }
        constexpr DslProperty excluded[]{DslProperty::Action, DslProperty::Material,
                                         DslProperty::BackdropBlur, DslProperty::InputShape};
        for (const auto property : excluded) {
            if (HasPreparedProperty(node, property)) {
                Error(node.line,
                      "Visual subtree cannot declare " + std::string(FindProperty(property)->name));
            }
        }
    }

    void CreateLabel(PreparedNode &out, const TypeDescriptor &type)
    {
        AddNode(out.line);
        AppendPreparedLabel(out, type, Contract(type));
    }

    void CountEffects(const PreparedNode &node)
    {
        bool effect = false;
        for (const auto &property : node.properties) {
            if (property.id == DslProperty::BackdropBlur && std::get<double>(property.value) > 0) {
                effect = true;
            }
        }
        for (const auto &binding : node.bindings) {
            if (binding.target == DslProperty::BackdropBlur) {
                effect = true;
            }
        }
        for (const auto &ref : node.theme_refs) {
            if (ref.target == DslProperty::BackdropBlur) {
                effect = true;
            }
        }
        if (effect && ++effect_regions_ > 8) {
            Error(node.line, "DSL surface effect region limit is 8");
        }
    }

    const ComponentSource &source_;
    const FrozenCatalog &catalog_;
    PropertyBinder binder_;
    CatalogLease catalog_lease_;
    std::map<TypeId, std::shared_ptr<const NodePropertyContract>> contracts_;
    std::vector<PreparedImage> images_;
    std::unordered_map<std::string, std::size_t> image_keys_;
    std::size_t node_count_{0};
    std::size_t effect_regions_{0};
};
} // namespace

PreparedComponent PrepareVisualSyntax(const SyntaxNode &syntax, ComponentSource source_info,
                                      std::size_t source_bytes,
                                      std::span<const PreparedRegionPlaceholder> pending_regions,
                                      CatalogLease catalog)
{
    ComponentCompiler compiler(source_info, catalog);
    auto root = compiler.Convert(syntax);

    for (const auto &placeholder : pending_regions) {
        auto *node = &root;
        for (const auto index : placeholder.node_path) {
            if (index >= node->children.size()) {
                throw LoadFailure({LoadStage::Semantic, source_info, node->line,
                                   "Pending region path is outside the prepared tree"});
            }
            node = &node->children[index];
        }
        if (placeholder.region.empty() || node->kind != Kind::Card || !node->region.empty()) {
            throw LoadFailure({LoadStage::Semantic, source_info, node->line,
                               "Pending region requires a unique named Box"});
        }
        node->region = placeholder.region;
        node->region_mounted = false;
    }

    ValidatePreparedTooltipTree(root, source_info, !pending_regions.empty());
    return PreparedComponentAccess::Make(std::move(source_info), std::move(root),
                                         compiler.TakeImages(), source_bytes, compiler.NodeCount(),
                                         std::move(catalog));
}

PreparedComponent PrepareComponent(std::string_view source, ComponentSource source_info,
                                   CatalogLease catalog)
{
    if (!catalog) {
        catalog = StandardDslCatalog();
    }
    if (source.size() > max_source_bytes) {
        throw LoadFailure({LoadStage::Semantic, source_info, 0, "DSL source exceeds 1 MiB limit"});
    }
    SyntaxNode syntax;
    try {
        syntax = ParseSyntax(
            source,
            {SourceId{1}, source_info.source_path.empty() ? "<memory>" : source_info.source_path});
    } catch (const compiler::CompilerError &error) {
        throw LoadFailure(
            {LoadStage::Syntax, source_info, error.Line(), error.Message(), error.Span()});
    }

    return PrepareVisualSyntax(syntax, std::move(source_info), source.size(), {},
                               std::move(catalog));
}

Blueprint ParseBlueprint(std::string_view source, ResolveImage resolve_image)
{
    return LinkComponent(PrepareComponent(source), std::move(resolve_image));
}

} // namespace prism::runtime
