#pragma once

#include "prism/protocols/broker.hpp"
#include "prism/svc/transport.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

namespace prism::sdk {

struct ModuleServiceState {
    svc::ServiceClientConnection client;
    std::unordered_set<std::uint64_t> active_calls;
    std::unordered_set<std::uint64_t> active_subs;
    std::uint64_t context_reg_req_id{0};
    bool connected{false};
};

} // namespace prism::sdk
