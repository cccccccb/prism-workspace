#pragma once

#include "prism/svc/protocol.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace prism::proto {

template <typename Dto> std::vector<std::uint8_t> EncodeDto(const Dto &dto)
{
    const std::string dumped = nlohmann::json(dto).dump();
    return std::vector<std::uint8_t>(dumped.begin(), dumped.end());
}

template <typename Dto> bool DecodeDto(std::span<const std::uint8_t> bytes, Dto &out)
{
    if (bytes.empty()) {
        out = Dto{};
        return true;
    }

    const auto parsed = nlohmann::json::parse(bytes.begin(), bytes.end(), nullptr, false);
    if (parsed.is_discarded()) {
        return false;
    }

    try {
        out = parsed.get<Dto>();
        return true;
    } catch (...) {
        return false;
    }
}

struct ErrorDetail {
    std::string message;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ErrorDetail, message)

} // namespace prism::proto
