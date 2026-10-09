#include "prism/runtime/dsl_catalog.hpp"
#include <utility>

namespace prism::runtime {
void RegisterStandardEnumTypes(CatalogBuilder &);

void RegisterStandardValueTypes(CatalogBuilder &builder)
{
    const DslValueType types[] = {DslValueType::Number, DslValueType::Boolean,
                                  DslValueType::String, DslValueType::Color,
                                  DslValueType::String, DslValueType::String};
    const StoredValueType storage[] = {StoredValueType::Number, StoredValueType::Boolean,
                                       StoredValueType::String, StoredValueType::Color,
                                       StoredValueType::String, StoredValueType::String};
    const std::string names[] = {"Number", "Boolean", "String", "Color", "Action", "Nodes"};
    for (unsigned i = 0; i < 6; ++i) {
        ValueTypeDescriptor type;
        type.key = {{"Prism.Core"}, {i + 1}};
        type.name = names[i];
        type.contract.type = types[i];
        type.contract.stored_type = storage[i];
        type.contract.min_value = -1e12;
        type.contract.max_value = 1e12;
        if (storage[i] == StoredValueType::Number || storage[i] == StoredValueType::Color) {
            type.contract.sources |= SourceBit(ValueSource::Theme);
        }
        if (i == 5) {
            type.role = ValueTypeRole::Nodes;
        }
        builder.AddValueType(std::move(type));
    }
    for (unsigned i = 0; i < 2; ++i) {
        ValueTypeDescriptor type;
        type.key = {{"Prism.Core"}, {7 + i}};
        type.name = i ? "ImageResource" : "Resource";
        type.contract.type = DslValueType::String;
        type.contract.stored_type = StoredValueType::Resource;
        type.contract.sources = SourceBit(ValueSource::Literal);
        type.contract.resource =
            i ? ResourceContract{ResourceKind::Image, {"image/png"}, 16 * 1024 * 1024}
              : ResourceContract{};
        builder.AddValueType(std::move(type));
    }
    RegisterStandardEnumTypes(builder);
}
} // namespace prism::runtime
