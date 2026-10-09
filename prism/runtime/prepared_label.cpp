#include "prepared_component_p.hpp"
#include "prism/runtime/node_property_contract.hpp"

namespace prism::runtime {
void AppendPreparedLabel(PreparedNode &out, const TypeDescriptor &type,
                         std::shared_ptr<const NodePropertyContract> contract)
{
    PreparedNode label;
    label.kind = type.kind;
    label.line = out.line;
    label.allowed_properties = type.allowed_properties;
    label.property_contract = std::move(contract);
    label.origin = out.origin;
    if (label.origin) {
        label.origin->generated = true;
    }
    for (auto it = out.properties.begin(); it != out.properties.end();) {
        if (it->id == DslProperty::Text) {
            label.properties.push_back(std::move(*it));
            it = out.properties.erase(it);
        } else {
            if (it->id == DslProperty::Font || it->id == DslProperty::LineHeight ||
                it->id == DslProperty::Foreground) {
                label.properties.push_back(*it);
            }
            ++it;
        }
    }
    for (auto it = out.bindings.begin(); it != out.bindings.end();) {
        if (it->target == DslProperty::Text) {
            label.bindings.push_back(std::move(*it));
            it = out.bindings.erase(it);
        } else {
            if (it->target == DslProperty::Font || it->target == DslProperty::LineHeight ||
                it->target == DslProperty::Foreground) {
                label.bindings.push_back(*it);
            }
            ++it;
        }
    }
    for (const auto &ref : out.theme_refs) {
        if (ref.target == DslProperty::Font || ref.target == DslProperty::LineHeight ||
            ref.target == DslProperty::Foreground) {
            label.theme_refs.push_back(ref);
        }
    }
    out.children.push_back(std::move(label));
}
} // namespace prism::runtime
