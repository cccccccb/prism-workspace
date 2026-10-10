#include "prism/runtime/resource_reference.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace prism::runtime {
namespace {
bool PngHeader(std::string_view bytes)
{
    constexpr std::array<unsigned char, 16> prefix{137, 80, 78, 71, 13,  10,  26,  10,
                                                   0,   0,  0,  13, 'I', 'H', 'D', 'R'};
    return bytes.size() >= 33 &&
           std::equal(prefix.begin(), prefix.end(), bytes.begin(),
                      [](unsigned char a, unsigned char b) { return a == b; });
}

bool ValidSnapshot(const ResourceLease &resource)
{
    if (!resource || !resource->bytes) {
        return false;
    }
    const auto &ref = resource->reference;
    const auto &bytes = *resource->bytes;
    return ref.provider == bytes.provider && ref.provider_instance &&
           ref.provider_instance == bytes.provider_instance && ref.path == bytes.path &&
           ref.content == bytes.digest && ref.byte_size == bytes.bytes.size() &&
           ref.container == bytes.metadata.container;
}
} // namespace

bool MatchesResource(const ResourceLease &resource, const ResourceContract &contract)
{
    if (!ValidResourceContract(contract) || !ValidSnapshot(resource)) {
        return false;
    }
    const auto &ref = resource->reference;
    const auto &metadata = resource->bytes->metadata;
    if (metadata.kind &&
        (*metadata.kind != (contract.kind == ResourceKind::Image ? SourceEntryKind::Image
                                                                 : SourceEntryKind::Binary) ||
         metadata.media_type != ref.media_type)) {
        return false;
    }
    return ref.kind == contract.kind && ref.byte_size <= contract.max_bytes &&
           std::find(contract.media_types.begin(), contract.media_types.end(), ref.media_type) !=
               contract.media_types.end() &&
           (ref.kind != ResourceKind::Image || PngHeader(resource->bytes->bytes));
}

ResourceLease ClassifyResource(const ResourceLease &input, const ResourceContract &contract)
{
    if (!ValidResourceContract(contract) || !ValidSnapshot(input)) {
        throw std::invalid_argument("Invalid resource contract or snapshot");
    }
    auto value = *input;
    value.reference.kind = contract.kind;
    value.reference.media_type =
        contract.kind == ResourceKind::Image ? "image/png" : "application/octet-stream";
    auto result = std::make_shared<const ResolvedResource>(std::move(value));
    if (!MatchesResource(result, contract)) {
        throw std::invalid_argument("Resource media or byte limit mismatch");
    }
    return result;
}
} // namespace prism::runtime
