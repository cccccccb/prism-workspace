#pragma once

#include "presets_codec.hpp"

#include "prism/protocols/presets.hpp"
#include "prism/svc/protocol.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::svc {

class PresetsStore {
public:
    PresetsStore(std::filesystem::path user_dir, std::vector<std::filesystem::path> system_dirs);

    void Load();

    std::uint64_t Revision() const noexcept
    {
        return revision_;
    }

    std::vector<proto::presets::WorkspacePreset> List() const;
    std::optional<proto::presets::WorkspacePreset> Get(std::string_view id) const;

    Status Save(const proto::presets::Save &req, proto::presets::WorkspacePreset &out_preset,
                std::string &out_error);
    Status Delete(std::string_view id, std::string &out_error);
    Status SetPinned(const proto::presets::SetPinned &req,
                     proto::presets::WorkspacePreset &out_preset, std::string &out_error);
    Status SetRecommendations(const proto::presets::SetRecommendations &req,
                              std::string &out_error);

private:
    struct AiTag {
        std::string reason;
    };

    void LoadSystemDirectory(const std::filesystem::path &dir);
    void LoadUserDirectory();
    void LoadOverridesFile();
    bool PersistUserPreset(const proto::presets::WorkspacePreset &preset, std::string &out_error);
    bool PersistOverrides(std::string &out_error);
    bool HasPresetId(const std::string &id) const noexcept;
    std::string GenerateUniqueUserId(std::string_view name) const;
    proto::presets::WorkspacePreset ApplyOverlay(const proto::presets::WorkspacePreset &base) const;

    std::filesystem::path user_dir_;
    std::vector<std::filesystem::path> system_dirs_;
    std::uint64_t revision_{1};

    std::map<std::string, proto::presets::WorkspacePreset> system_presets_;
    std::map<std::string, proto::presets::WorkspacePreset> user_presets_;
    std::map<std::string, PresetPinOverride> system_overrides_;
    std::unordered_map<std::string, AiTag> ai_tags_;
    std::map<std::string, proto::presets::WorkspacePreset> ai_ephemeral_;
};

} // namespace prism::svc
