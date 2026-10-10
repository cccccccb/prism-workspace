#include "dsl_component_preparation_p.hpp"
#include "prism/runtime/dsl_schema.hpp"
#include <algorithm>

namespace prism::runtime {
void ExpandedComponentCompiler::Slot(const ExpandedNode &input, const TypeDescriptor &type,
                                     const std::vector<std::size_t> &path, bool placeholder,
                                     bool visual)
{
    if (!layout_ || placeholder || visual) {
        Fail(input.span, "Slot requires a layout outside placeholders and Visual subtrees");
    }
    const auto field = std::find_if(
        input.properties.begin(), input.properties.end(),
        [&type](const auto &property) { return property.property.key == type.slot_component; });
    const auto *value =
        field == input.properties.end() ? nullptr : std::get_if<PropertyValue>(&field->value);
    const auto *id = value ? std::get_if<std::string>(value) : nullptr;
    if (!id || id->empty() || id->size() > 128) {
        Fail(input.span, "Slot requires a static bounded mount identity");
    }
    if (std::any_of(slots_.begin(), slots_.end(),
                    [id](const auto &slot) { return slot.component == *id; })) {
        Fail(input.span, "Duplicate Slot mount identity: " + *id);
    }
    if (slots_.size() >= kMaxLoadComponents) {
        Fail(input.span, "Layout Slot count exceeds the loading budget");
    }
    CheckPlaceholder(input, type);
    slots_.push_back({*id, path, static_cast<int>(input.span.begin.line)});
}

void ExpandedComponentCompiler::CheckPlaceholder(const ExpandedNode &input,
                                                 const TypeDescriptor &type) const
{
    // Capabilities and native roles survive renamed controls and component expansion.
    if ((type.allowed_properties & PropertyBit(DslProperty::Action)) ||
        type.kind == Kind::TextField || type.kind == Kind::TextArea ||
        type.kind == Kind::ScrollView || type.kind == Kind::RadioGroup ||
        type.kind == Kind::SegmentGroup || type.kind == Kind::Radio || type.kind == Kind::Segment ||
        type.kind == Kind::Checkbox || type.kind == Kind::Tooltip || type.kind == Kind::Popup ||
        type.kind == Kind::Menu || type.kind == Kind::MenuItem || type.kind == Kind::MenuBack ||
        std::any_of(input.extensions.begin(), input.extensions.end(), [](const auto &extension) {
            return std::holds_alternative<GestureSpec>(extension.value);
        })) {
        Fail(input.span, "Slot placeholder must be inert");
    }
}
} // namespace prism::runtime
