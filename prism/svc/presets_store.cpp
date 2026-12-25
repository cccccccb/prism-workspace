#include "presets_store.hpp"

#include <algorithm>
#include <cctype>
#include <iostream>

namespace prism::svc {

namespace {

constexpr std::size_t kMaxSystemFiles = 64U;
constexpr std::size_t kMaxUserPresets = 64U;
constexpr std::size_t kMaxAiRecommendations = 8U;

bool PresetSortLess(const proto::presets::WorkspacePreset &a,
                    const proto::presets::WorkspacePreset &b) noexcept
{
    if (a.pin_order != b.pin_order) {
        return a.pin_order < b.pin_order;
    }
    if (a.name != b.name) {
        return a.name < b.name;
    }
    return a.id < b.id;
}

} // namespace

PresetsStore::PresetsStore(std::filesystem::path user_dir,
                           std::vector<std::filesystem::path> system_dirs)
    : user_dir_(std::move(user_dir)), system_dirs_(std::move(system_dirs))
{
}

void PresetsStore::Load()
{
    system_presets_.clear();
    user_presets_.clear();
    system_overrides_.clear();

    for (const auto &dir : system_dirs_) {
        LoadSystemDirectory(dir);
    }
    LoadUserDirectory();
    LoadOverridesFile();
}

void PresetsStore::LoadSystemDirectory(const std::filesystem::path &dir)
{
    std::error_code ec;
    if (dir.empty() || !std::filesystem::is_directory(dir, ec) || ec) {
        return;
    }

    std::vector<std::filesystem::path> files;
    for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) {
            break;
        }
        if (entry.is_symlink(ec) || !entry.is_regular_file(ec) ||
            entry.path().extension() != ".json") {
            continue;
        }
        files.push_back(entry.path());
    }

    std::sort(files.begin(), files.end());
    const std::size_t limit = std::min(files.size(), kMaxSystemFiles);
    for (std::size_t i = 0; i < limit; ++i) {
        proto::presets::WorkspacePreset preset;
        std::string err;
        if (LoadPresetJsonFile(files[i], proto::presets::PresetSource::System, preset, &err)) {
            system_presets_[preset.id] = std::move(preset);
        } else {
            std::cerr << "prism.presets: skipping invalid system preset '" << files[i].string()
                      << "': " << err << "\n";
        }
    }
}

void PresetsStore::LoadUserDirectory()
{
    std::error_code ec;
    if (user_dir_.empty() || !std::filesystem::is_directory(user_dir_, ec) || ec) {
        return;
    }

    std::vector<std::filesystem::path> files;
    for (const auto &entry : std::filesystem::directory_iterator(user_dir_, ec)) {
        if (ec) {
            break;
        }
        if (entry.is_symlink(ec) || !entry.is_regular_file(ec) ||
            entry.path().extension() != ".json") {
            continue;
        }
        if (entry.path().filename() == kPresetOverridesFilename) {
            continue;
        }
        files.push_back(entry.path());
    }

    std::sort(files.begin(), files.end());
    for (const auto &file : files) {
        if (user_presets_.size() >= kMaxUserPresets) {
            break;
        }
        proto::presets::WorkspacePreset preset;
        if (LoadPresetJsonFile(file, proto::presets::PresetSource::User, preset) &&
            !system_presets_.contains(preset.id)) {
            user_presets_[preset.id] = std::move(preset);
        }
    }
}

void PresetsStore::LoadOverridesFile()
{
    if (user_dir_.empty()) {
        return;
    }
    (void)LoadPinOverridesJsonFile(user_dir_ / std::string(kPresetOverridesFilename),
                                   system_overrides_);
}

proto::presets::WorkspacePreset
PresetsStore::ApplyOverlay(const proto::presets::WorkspacePreset &base) const
{
    proto::presets::WorkspacePreset out = base;
    if (base.source == proto::presets::PresetSource::System) {
        if (const auto it = system_overrides_.find(base.id); it != system_overrides_.end()) {
            out.pinned = it->second.pinned;
            out.pin_order = it->second.pin_order;
        }
    }
    if (const auto ait = ai_tags_.find(base.id); ait != ai_tags_.end()) {
        out.ai_recommended = true;
        out.ai_reason = ait->second.reason;
    }
    return out;
}

std::vector<proto::presets::WorkspacePreset> PresetsStore::List() const
{
    std::vector<proto::presets::WorkspacePreset> out;
    out.reserve(system_presets_.size() + user_presets_.size() + ai_ephemeral_.size());

    for (const auto &[id, preset] : system_presets_) {
        out.push_back(ApplyOverlay(preset));
    }
    for (const auto &[id, preset] : user_presets_) {
        out.push_back(ApplyOverlay(preset));
    }
    for (const auto &[id, preset] : ai_ephemeral_) {
        out.push_back(preset);
    }

    std::sort(out.begin(), out.end(), PresetSortLess);
    return out;
}

std::optional<proto::presets::WorkspacePreset> PresetsStore::Get(std::string_view id) const
{
    const std::string key(id);
    if (const auto it = system_presets_.find(key); it != system_presets_.end()) {
        return ApplyOverlay(it->second);
    }
    if (const auto it = user_presets_.find(key); it != user_presets_.end()) {
        return ApplyOverlay(it->second);
    }
    if (const auto it = ai_ephemeral_.find(key); it != ai_ephemeral_.end()) {
        return it->second;
    }
    return std::nullopt;
}

bool PresetsStore::HasPresetId(const std::string &id) const noexcept
{
    return system_presets_.contains(id) || user_presets_.contains(id);
}

std::string PresetsStore::GenerateUniqueUserId(std::string_view name) const
{
    std::string slug = "user_";
    for (const char ch : name) {
        const auto u = static_cast<unsigned char>(ch);
        if (std::isalnum(u) != 0) {
            slug.push_back(static_cast<char>(std::tolower(u)));
        } else if (slug.back() != '_') {
            slug.push_back('_');
        }
        if (slug.size() >= 40U) {
            break;
        }
    }
    while (slug.size() > 5U && slug.back() == '_') {
        slug.pop_back();
    }
    if (slug == "user_") {
        slug = "user_workspace";
    }

    if (!HasPresetId(slug)) {
        return slug;
    }

    for (std::uint32_t suffix = 2U; suffix < 10000U; ++suffix) {
        const std::string candidate = slug + "_" + std::to_string(suffix);
        if (!HasPresetId(candidate)) {
            return candidate;
        }
    }
    return slug + "_" + std::to_string(PresetNowEpochMs());
}

bool PresetsStore::PersistUserPreset(const proto::presets::WorkspacePreset &preset,
                                     std::string &out_error)
{
    if (user_dir_.empty()) {
        return true;
    }
    return SavePresetJsonFileAtomic(user_dir_ / (preset.id + ".json"), preset, out_error);
}

bool PresetsStore::PersistOverrides(std::string &out_error)
{
    if (user_dir_.empty()) {
        return true;
    }
    return SavePinOverridesJsonFileAtomic(user_dir_ / std::string(kPresetOverridesFilename),
                                          system_overrides_, out_error);
}

Status PresetsStore::Save(const proto::presets::Save &req,
                          proto::presets::WorkspacePreset &out_preset, std::string &out_error)
{
    if (req.name.empty() || req.name.size() > kPresetMaxNameLen) {
        out_error = "Preset name must be between 1 and 80 characters";
        return Status::InvalidArgument;
    }
    if (req.category.size() > kPresetMaxCategoryLen || req.icon.size() > kPresetMaxIconLen) {
        out_error = "Preset category or icon exceeds length limit";
        return Status::InvalidArgument;
    }

    const std::string id = req.id.empty() ? GenerateUniqueUserId(req.name) : req.id;
    if (!ValidPresetId(id)) {
        out_error = "Invalid preset identifier";
        return Status::InvalidArgument;
    }
    if (system_presets_.contains(id)) {
        out_error = "Read-only system preset cannot be overwritten; save under a new id";
        return Status::PermissionDenied;
    }
    if (!user_presets_.contains(id) && user_presets_.size() >= kMaxUserPresets) {
        out_error = "Maximum user preset limit reached";
        return Status::Busy;
    }

    std::vector<proto::presets::PresetSlotPreview> projected;
    if (!ValidateAndProjectPresetNodes(req.nodes, projected, &out_error)) {
        return Status::InvalidArgument;
    }

    proto::presets::WorkspacePreset next;
    next.id = id;
    next.name = req.name;
    next.category = req.category.empty() ? std::string(kPresetDefaultCategory) : req.category;
    next.icon = req.icon;
    next.source = proto::presets::PresetSource::User;
    next.read_only = false;
    next.pinned = req.pinned;
    next.pin_order = req.pin_order;
    next.updated_ms = PresetNowEpochMs();
    next.nodes = req.nodes;
    next.slots = std::move(projected);

    if (!PersistUserPreset(next, out_error)) {
        return Status::InternalError;
    }

    ai_ephemeral_.erase(id);
    user_presets_[id] = next;
    ++revision_;
    out_preset = ApplyOverlay(next);
    return Status::Ok;
}

Status PresetsStore::Delete(std::string_view id, std::string &out_error)
{
    const std::string key(id);
    if (system_presets_.contains(key)) {
        out_error = "Read-only system preset cannot be deleted";
        return Status::PermissionDenied;
    }

    const auto it = user_presets_.find(key);
    if (it == user_presets_.end()) {
        out_error = "Preset not found";
        return Status::NotFound;
    }

    if (!user_dir_.empty()) {
        std::error_code ec;
        std::filesystem::remove(user_dir_ / (key + ".json"), ec);
    }

    user_presets_.erase(it);
    ai_tags_.erase(key);
    ++revision_;
    return Status::Ok;
}

Status PresetsStore::SetPinned(const proto::presets::SetPinned &req,
                               proto::presets::WorkspacePreset &out_preset, std::string &out_error)
{
    if (const auto it = system_presets_.find(req.id); it != system_presets_.end()) {
        const auto prev = system_overrides_;
        system_overrides_[req.id] = {req.pinned, req.pin_order};
        if (!PersistOverrides(out_error)) {
            system_overrides_ = prev;
            return Status::InternalError;
        }
        ++revision_;
        out_preset = ApplyOverlay(it->second);
        return Status::Ok;
    }

    if (const auto it = user_presets_.find(req.id); it != user_presets_.end()) {
        proto::presets::WorkspacePreset updated = it->second;
        updated.pinned = req.pinned;
        updated.pin_order = req.pin_order;
        updated.updated_ms = PresetNowEpochMs();
        if (!PersistUserPreset(updated, out_error)) {
            return Status::InternalError;
        }
        it->second = updated;
        ++revision_;
        out_preset = ApplyOverlay(updated);
        return Status::Ok;
    }

    if (ai_ephemeral_.contains(req.id)) {
        out_error = "Save an AI-suggested preset before pinning it";
        return Status::InvalidArgument;
    }

    out_error = "Preset not found";
    return Status::NotFound;
}

Status PresetsStore::SetRecommendations(const proto::presets::SetRecommendations &req,
                                        std::string &out_error)
{
    if (req.items.size() > kMaxAiRecommendations) {
        out_error = "Too many AI workspace recommendations";
        return Status::InvalidArgument;
    }

    std::unordered_map<std::string, AiTag> next_tags;
    std::map<std::string, proto::presets::WorkspacePreset> next_ephemeral;
    std::int32_t order_cursor = 1000;

    for (const auto &item : req.items) {
        if (!ValidPresetId(item.preset_id) || item.reason.size() > kPresetMaxReasonLen) {
            out_error = "Invalid AI recommendation preset_id or reason";
            return Status::InvalidArgument;
        }

        const bool known =
            system_presets_.contains(item.preset_id) || user_presets_.contains(item.preset_id);
        if (known) {
            next_tags[item.preset_id] = {item.reason};
            continue;
        }

        if (item.ephemeral_nodes.empty() || item.ephemeral_name.empty() ||
            item.ephemeral_name.size() > kPresetMaxNameLen ||
            item.ephemeral_category.size() > kPresetMaxCategoryLen ||
            item.ephemeral_icon.size() > kPresetMaxIconLen) {
            out_error = "Unknown preset_id without valid ephemeral template";
            return Status::InvalidArgument;
        }

        std::vector<proto::presets::PresetSlotPreview> projected;
        if (!ValidateAndProjectPresetNodes(item.ephemeral_nodes, projected, &out_error)) {
            return Status::InvalidArgument;
        }

        proto::presets::WorkspacePreset ep;
        ep.id = item.preset_id;
        ep.name = item.ephemeral_name;
        ep.category = item.ephemeral_category.empty() ? std::string(kPresetDefaultCategory)
                                                      : item.ephemeral_category;
        ep.icon = item.ephemeral_icon;
        ep.source = proto::presets::PresetSource::AiEphemeral;
        ep.read_only = false;
        ep.pinned = false;
        ep.pin_order = order_cursor++;
        ep.ai_recommended = true;
        ep.ai_reason = item.reason;
        ep.updated_ms = PresetNowEpochMs();
        ep.nodes = item.ephemeral_nodes;
        ep.slots = std::move(projected);
        next_ephemeral[ep.id] = std::move(ep);
    }

    ai_tags_ = std::move(next_tags);
    ai_ephemeral_ = std::move(next_ephemeral);
    ++revision_;
    return Status::Ok;
}

} // namespace prism::svc
