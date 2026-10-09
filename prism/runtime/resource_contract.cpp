#include "prism/runtime/resource_contract.hpp"
#include <set>

namespace prism::runtime {
bool ValidResourceContract(const ResourceContract &contract)
{
    if (!contract.max_bytes || contract.max_bytes > 16 * 1024 * 1024 ||
        contract.media_types.empty() || contract.media_types.size() > 16 ||
        (contract.kind != ResourceKind::Binary && contract.kind != ResourceKind::Image)) {
        return false;
    }
    std::set<std::string> unique;
    for (const auto &media : contract.media_types) {
        if (!unique.insert(media).second ||
            (contract.kind == ResourceKind::Binary && media != "application/octet-stream") ||
            (contract.kind == ResourceKind::Image && media != "image/png")) {
            return false;
        }
    }
    return true;
}
} // namespace prism::runtime
