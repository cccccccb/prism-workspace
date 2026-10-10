#pragma once
#include "prism/runtime/frontend_compilation.hpp"

namespace prism::runtime {
struct FrontendSourceReceipt {
    SourceLease source;
    SourceId id;
};

struct FrontendCandidate::Data {
    FrontendKind kind;
    FrontendPayload payload;
    ComponentSource source;
    ModuleContentLock lock;
    ContentDigest digest;
    std::vector<FrontendSourceReceipt> receipts;
    std::size_t source_bytes{};
    std::size_t dsl_source_bytes{};
};
} // namespace prism::runtime
