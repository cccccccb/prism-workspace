#pragma once

#include "prism/protocols/presets.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace prism::svc {

inline constexpr std::size_t kPresetMaxIdLen = 64U;
inline constexpr std::size_t kPresetMaxNameLen = 80U;
inline constexpr std::size_t kPresetMaxCategoryLen = 32U;
inline constexpr std::size_t kPresetMaxIconLen = 64U;
inline constexpr std::size_t kPresetMaxReasonLen = 200U;
inline constexpr std::string_view kPresetDefaultCategory = "custom";
inline constexpr std::string_view kPresetOverridesFilename = "_overrides.json";

struct PresetPinOverride {
    bool pinned{false};
    std::int32_t pin_order{100};
};

bool ValidPresetId(std::string_view text) noexcept;
bool ValidPresetAppId(std::string_view text) noexcept;
std::uint64_t PresetNowEpochMs() noexcept;

bool ValidateAndProjectPresetNodes(const std::vector<proto::presets::PresetNode> &nodes,
                                   std::vector<proto::presets::PresetSlotPreview> &out_slots,
                                   std::string *diagnostic = nullptr);

bool LoadPresetJsonFile(const std::filesystem::path &path, proto::presets::PresetSource source,
                        proto::presets::WorkspacePreset &out_preset,
                        std::string *diagnostic = nullptr);

bool SavePresetJsonFileAtomic(const std::filesystem::path &target,
                              const proto::presets::WorkspacePreset &preset,
                              std::string &out_error);

bool LoadPinOverridesJsonFile(const std::filesystem::path &path,
                              std::map<std::string, PresetPinOverride> &out_overrides);

bool SavePinOverridesJsonFileAtomic(const std::filesystem::path &target,
                                    const std::map<std::string, PresetPinOverride> &overrides,
                                    std::string &out_error);

} // namespace prism::svc
