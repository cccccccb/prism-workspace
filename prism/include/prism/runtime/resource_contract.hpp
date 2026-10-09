#pragma once
#include <cstddef>
#include <string>
#include <vector>

namespace prism::runtime {
enum class ResourceKind { Binary, Image };

struct ResourceContract {
    ResourceKind kind{ResourceKind::Binary};
    std::vector<std::string> media_types{"application/octet-stream"};
    std::size_t max_bytes{16 * 1024 * 1024};
};

bool ValidResourceContract(const ResourceContract &);
} // namespace prism::runtime
