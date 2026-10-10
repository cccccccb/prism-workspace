#include "dsl_component_preparation_p.hpp"
#include "dsl_tooltip_p.hpp"
#include "prepared_component_p.hpp"
#include <algorithm>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace prism::runtime {
ExpandedComponentCompiler::ExpandedComponentCompiler(ExpandedComponentLease expanded,
                                                     std::stop_token stop,
                                                     ComponentPreparationLimits limits, bool layout)
    : expanded_(std::move(expanded)), stop_(stop), limits_(limits), layout_(layout)
{
    if (!expanded_ || !limits.nodes || limits.nodes > 8192 || !limits.depth || limits.depth > 64 ||
        !limits.retained_bytes || limits.retained_bytes > 32 * 1024 * 1024) {
        throw std::invalid_argument("Invalid expanded preparation context/limits");
    }
    module_ = expanded_->Module();
    catalog_ = module_->Catalog();
    entry_ = module_->Declaration(expanded_->Entry());
}

ComponentSource ExpandedComponentCompiler::Source(SourceSpan span) const
{
    for (const auto &source : module_->Sources()) {
        if (source.id == span.source) {
            return {entry_->name, source.source->uri, {}};
        }
    }
    return {entry_->name, {}, {}};
}

void ExpandedComponentCompiler::Fail(SourceSpan span, std::string message, LoadStage stage) const
{
    throw LoadFailure(
        {stage, Source(span), static_cast<int>(span.begin.line), std::move(message), span});
}

void ExpandedComponentCompiler::Check(SourceSpan span) const
{
    if (stop_.stop_requested()) {
        Fail(span, "Expanded preparation cancelled", LoadStage::Cancelled);
    }
}

void ExpandedComponentCompiler::CountNode(SourceSpan span, std::size_t depth)
{
    Check(span);
    if (++nodes_ > limits_.nodes || depth > limits_.depth) {
        Fail(span, "Final prepared tree node/depth budget exceeded");
    }
}

std::shared_ptr<const NodePropertyContract>
ExpandedComponentCompiler::Contract(const TypeDescriptor &type)
{
    const auto id = catalog_->Identity(type.key);
    auto &contract = contracts_[id];
    if (!contract) {
        contract = std::make_shared<const NodePropertyContract>(catalog_, id);
    }
    return contract;
}

PreparedNode ExpandedComponentCompiler::Node(const ExpandedNode &input, std::size_t depth,
                                             std::vector<std::size_t> &path, bool placeholder,
                                             bool visual)
{
    CountNode(input.span, depth);
    const auto *type = catalog_->FindType(input.type);
    if (!type || type->lowering == TypeLowering::Content) {
        Fail(input.span, "Unexpanded compile-time type in prepared tree");
    }
    visual = visual || type->kind == Kind::Visual;
    if (type->lowering == TypeLowering::Slot) {
        Slot(input, *type, path, placeholder, visual);
        placeholder = true;
    } else if (placeholder) {
        CheckPlaceholder(input, *type);
    }
    PreparedNode out;
    out.kind = type->kind;
    if (type->lowering == TypeLowering::Slot) {
        out.region = slots_.back().component;
    }
    out.line = static_cast<int>(input.span.begin.line);
    out.allowed_properties = type->allowed_properties;
    out.property_contract = Contract(*type);
    out.origin = ComponentNodeOrigin{input.span, input.instance.value, input.id.value, false};
    for (const auto &property : input.properties) {
        if (property.property.key != type->slot_component) {
            Property(out, property);
        }
    }
    // Registry defaults apply only when the author supplied no value/model/theme source.
    for (const auto &key : type->properties) {
        const auto *descriptor = catalog_->FindProperty(key);
        if (!descriptor->target ||
            std::any_of(input.properties.begin(), input.properties.end(),
                        [&key](const auto &value) { return value.property.key == key; })) {
            continue;
        }
        if (descriptor->default_value) {
            std::visit(
                [&out, descriptor](const auto &value) {
                    if constexpr (!std::is_same_v<std::decay_t<decltype(value)>,
                                                  contracts::ResourceId>) {
                        out.properties.push_back({*descriptor->target, value});
                    }
                },
                *descriptor->default_value);
        } else if (*descriptor->target == DslProperty::Spacing && type->default_spacing > 0) {
            out.properties.push_back({*descriptor->target, type->default_spacing});
        }
    }
    Extensions(out, input);
    if (input.geometry) {
        if (const auto *contour = std::get_if<contracts::Contour>(&input.geometry->value)) {
            out.contour = *contour;
        } else {
            out.contour_recipe = std::get<AttachedPanelRecipe>(input.geometry->value);
        }
    }
    out.children.reserve(input.children.size() + (type->label_type ? 1 : 0));
    for (const auto &child : input.children) {
        path.push_back(out.children.size());
        out.children.push_back(Node(child, depth + 1, path, placeholder, visual));
        path.pop_back();
    }
    if (type->label_type) {
        CountNode(input.span, depth + 1);
        const auto &label = *catalog_->FindType(*type->label_type);
        AppendPreparedLabel(out, label, Contract(label));
    }
    return out;
}

void ExpandedComponentCompiler::Property(PreparedNode &out, const ExpandedProperty &input)
{
    if (!input.property.native_slot) {
        Fail(input.span, "Property has no registered native lowering");
    }
    const auto slot = *input.property.native_slot;
    if (const auto *model = std::get_if<ModelSlotRef>(&input.value)) {
        out.bindings.push_back({ModelName(*model), slot});
        return;
    }
    if (const auto *theme = std::get_if<BoundThemeValue>(&input.value)) {
        out.theme_refs.push_back({theme->name, slot});
        return;
    }
    const auto *descriptor = catalog_->FindProperty(input.property.property);
    if (const auto *resource = std::get_if<BoundResourceValue>(&input.value)) {
        if (!descriptor->resource || !MatchesResource(resource->value, *descriptor->resource)) {
            Fail(input.span, "Prepared resource violates registered property contract");
        }
        PreparedImage image{resource->value->bytes->uri, out.line, resource->value,
                            resource->origin, Source(resource->origin)};
        const auto [position, inserted] = image_keys_.emplace(image.Key(), images_.size());
        if (inserted) {
            images_.push_back(std::move(image));
        }
        out.properties.push_back({slot, ImageReference{position->second}});
    } else {
        const auto &value = std::get<PropertyValue>(input.value);
        std::visit(
            [&out, slot](const auto &literal) {
                using T = std::decay_t<decltype(literal)>;
                if constexpr (!std::is_same_v<T, contracts::ResourceId>) {
                    out.properties.push_back({slot, literal});
                }
            },
            value);
    }
}

void ExpandedComponentCompiler::Extensions(PreparedNode &out, const ExpandedNode &input)
{
    for (const auto &extension : input.extensions) {
        if (const auto *state = std::get_if<ExpandedStateExtension>(&extension.value)) {
            StateRule rule{state->condition, {}, {}};
            for (const auto &property : state->properties) {
                const auto slot = *property.property.native_slot;
                if (const auto *theme = std::get_if<BoundThemeValue>(&property.value)) {
                    rule.theme_refs.push_back({theme->name, slot});
                } else {
                    rule.properties.push_back({slot, std::get<PropertyValue>(property.value)});
                }
            }
            out.state_rules.push_back(std::move(rule));
        } else if (const auto *transition =
                       std::get_if<BoundTransitionExtension>(&extension.value)) {
            out.transitions.push_back(transition->spec);
        } else {
            out.gesture = std::get<GestureSpec>(extension.value);
        }
    }
}

PreparedComponent ExpandedComponentCompiler::Run()
{
    Check(entry_->span);
    auto models = Models();
    auto trace = Trace();
    std::vector<std::size_t> path;
    auto root = Node(expanded_->Root(), 1, path);
    root.model_contract = std::move(models);
    root.component_trace = std::move(trace);
    ValidatePreparedTooltipTree(root, Source(entry_->span), layout_);

    std::size_t source_bytes{};
    for (const auto &source : module_->Sources()) {
        source_bytes += source.source->bytes.size();
    }
    auto result = PreparedComponentAccess::Make(Source(entry_->span), std::move(root),
                                                std::move(images_), source_bytes, nodes_, catalog_);
    if (result.RetainedBytes() > limits_.retained_bytes) {
        Fail(entry_->span, "Prepared retained-byte budget exceeded");
    }
    Check(entry_->span);
    return result;
}

PreparedComponent PrepareExpandedComponent(ExpandedComponentLease expanded, std::stop_token stop,
                                           ComponentPreparationLimits limits)
{
    return ExpandedComponentCompiler(std::move(expanded), stop, limits).Run();
}

PreparedLayout ExpandedComponentCompiler::RunLayout()
{
    auto body = Run();
    auto result = PreparedLayout::FromPrepared(std::move(body), std::move(slots_));
    if (result.RetainedBytes() > limits_.retained_bytes) {
        Fail(entry_->span, "Prepared layout retained-byte budget exceeded");
    }
    Check(entry_->span);
    return result;
}

PreparedLayout PrepareExpandedLayout(ExpandedComponentLease expanded, std::stop_token stop,
                                     ComponentPreparationLimits limits)
{
    return ExpandedComponentCompiler(std::move(expanded), stop, limits, true).RunLayout();
}
} // namespace prism::runtime
