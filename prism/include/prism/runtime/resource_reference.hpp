#pragma once
#include "prism/runtime/dsl_identity.hpp"
#include "prism/runtime/dsl_source.hpp"
#include "prism/runtime/resource_contract.hpp"

namespace prism::runtime {
// Runtime cache identity. The provider instance is excluded from persistent locks.
struct ResourceRef {
    ModuleId module;
    SourceProviderId provider;
    std::uint64_t provider_instance{};
    std::string path;
    ContentDigest content;
    std::size_t byte_size{};
    ResourceKind kind{ResourceKind::Binary};
    std::string media_type{"application/octet-stream"};
    ContentDigest container{};
    auto operator<=>(const ResourceRef &) const = default;
};

struct ResolvedResource {
    ResourceRef reference;
    SourceLease bytes;
};

using ResourceLease = std::shared_ptr<const ResolvedResource>;

// Header/media validation only. Decoding and GPU ownership remain separate.
ResourceLease ClassifyResource(const ResourceLease &, const ResourceContract &);
bool MatchesResource(const ResourceLease &, const ResourceContract &);
} // namespace prism::runtime
