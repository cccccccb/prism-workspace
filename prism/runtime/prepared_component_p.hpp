#pragma once

#include "prism/runtime/prepared_component.hpp"
#include <utility>

namespace prism::runtime {

struct PreparedComponent::Data {
    ComponentSource source;
    CatalogLease catalog;
    PreparedNode root;
    std::vector<PreparedImage> images;
    std::size_t source_bytes{0};
    std::size_t node_count{0};
    std::uint64_t property_contract_bytes{0};
    std::uint64_t image_bytes{0};
};

struct SyntaxNode;

// Generic composition metadata supplied after the caller validates syntax and
// paths. Ordinary visual preparation supplies no pending region placeholders.
struct PreparedRegionPlaceholder {
    std::string_view region;
    std::span<const std::size_t> node_path;
};

// Internal access keeps the public prepared result immutable and AST-free.
struct PreparedComponentAccess {
    static PreparedComponent Make(ComponentSource source, PreparedNode root,
                                  std::vector<PreparedImage> images, std::size_t bytes,
                                  std::size_t nodes, CatalogLease catalog = StandardDslCatalog());
};

void AppendPreparedLabel(PreparedNode &, const TypeDescriptor &,
                         std::shared_ptr<const NodePropertyContract>);

PreparedComponent
PrepareVisualSyntax(const SyntaxNode &, ComponentSource, std::size_t bytes,
                    std::span<const PreparedRegionPlaceholder> pending_regions = {},
                    CatalogLease catalog = StandardDslCatalog());

} // namespace prism::runtime
