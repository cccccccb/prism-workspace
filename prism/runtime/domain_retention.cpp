#include "prism/runtime/domain_binder.hpp"
#include "retained_bytes_p.hpp"

namespace prism::runtime {
namespace {
using namespace retained_detail;

std::uint64_t Scalar(const PropertyValue &value) noexcept
{
    const auto *text = std::get_if<std::string>(&value);
    return text ? Text(*text) : 0;
}

std::uint64_t Token(const DomainTokenReference &token) noexcept
{
    auto bytes = Text(token.name) + Texts(token.contract.accepted_strings);
    if (token.value_type) {
        bytes += Text(token.value_type->module.value);
    }
    if (token.contract.default_value) {
        bytes += Scalar(*token.contract.default_value);
    }
    if (token.contract.resource) {
        bytes += Texts(token.contract.resource->media_types);
    }
    return bytes;
}
} // namespace

std::uint64_t BoundDomainRetainedBytes(const BoundDomain &node) noexcept
{
    auto bytes = sizeof(BoundDomain) + Text(node.key.module.value) + Storage(node.children);
    for (const auto &[role, field] : node.fields) {
        bytes += sizeof(decltype(node.fields)::value_type) + map_node_bytes;
        if (const auto *scalar = std::get_if<PropertyValue>(&field.value)) {
            bytes += Scalar(*scalar);
        } else if (const auto *values = std::get_if<std::vector<PropertyValue>>(&field.value)) {
            bytes += Storage(*values);
            for (const auto &value : *values) {
                bytes += Scalar(value);
            }
        } else {
            bytes += Token(std::get<DomainTokenReference>(field.value));
        }
    }
    for (const auto &child : node.children) {
        // Inline children were already charged in the vector storage above.
        bytes += BoundDomainRetainedBytes(child) - sizeof(BoundDomain);
    }
    return bytes;
}
} // namespace prism::runtime
