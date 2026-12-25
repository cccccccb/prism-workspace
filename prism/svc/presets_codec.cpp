#include "presets_codec.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <fcntl.h>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <unistd.h>
#include <unordered_set>

namespace prism::svc {

namespace {

constexpr std::size_t kMaxPresetFileBytes = 64U * 1024U;
constexpr std::size_t kMaxPresetNodes = 23U;
constexpr std::size_t kMaxPresetLeaves = 12U;
constexpr int kMaxTreeDepth = 8;
constexpr double kMinSplitRatio = 0.15;
constexpr double kMaxSplitRatio = 0.85;

struct NodeKindEntry {
    std::string_view label;
    proto::presets::PresetNodeKind kind;
};

struct SplitAxisEntry {
    std::string_view label;
    proto::presets::SplitAxis axis;
};

constexpr std::array<NodeKindEntry, 2> kNodeKinds = {{
    {"leaf", proto::presets::PresetNodeKind::Leaf},
    {"split", proto::presets::PresetNodeKind::Split},
}};

constexpr std::array<SplitAxisEntry, 2> kSplitAxes = {{
    {"horizontal", proto::presets::SplitAxis::Horizontal},
    {"vertical", proto::presets::SplitAxis::Vertical},
}};

std::optional<proto::presets::PresetNodeKind> ParseNodeKind(std::string_view text) noexcept
{
    for (const auto &entry : kNodeKinds) {
        if (entry.label == text) {
            return entry.kind;
        }
    }
    return std::nullopt;
}

std::string_view NodeKindLabel(proto::presets::PresetNodeKind kind) noexcept
{
    for (const auto &entry : kNodeKinds) {
        if (entry.kind == kind) {
            return entry.label;
        }
    }
    return "leaf";
}

std::optional<proto::presets::SplitAxis> ParseSplitAxis(std::string_view text) noexcept
{
    for (const auto &entry : kSplitAxes) {
        if (entry.label == text) {
            return entry.axis;
        }
    }
    return std::nullopt;
}

std::string_view SplitAxisLabel(proto::presets::SplitAxis axis) noexcept
{
    for (const auto &entry : kSplitAxes) {
        if (entry.axis == axis) {
            return entry.label;
        }
    }
    return "horizontal";
}

struct PresetNodeFileDto {
    std::string kind{"leaf"};
    std::string axis{"horizontal"};
    double ratio{0.5};
    std::uint32_t first_child{0};
    std::uint32_t second_child{0};
    std::uint32_t slot_id{0};
    std::string app_id;
};

struct PresetFileDto {
    std::string id;
    std::string name;
    std::string category;
    std::string icon;
    bool pinned{false};
    std::int32_t pin_order{100};
    std::uint64_t updated_ms{0};
    std::vector<PresetNodeFileDto> nodes;
};

struct PinOverrideDto {
    bool pinned{false};
    std::int32_t pin_order{100};
};

struct OverridesFileDto {
    std::map<std::string, PinOverrideDto> system_pins;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PresetNodeFileDto, kind, axis, ratio, first_child,
                                                second_child, slot_id, app_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PresetFileDto, id, name, category, icon, pinned,
                                                pin_order, updated_ms, nodes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PinOverrideDto, pinned, pin_order)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(OverridesFileDto, system_pins)

bool ReadFileBounded(const std::filesystem::path &path, std::string &out)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return false;
    }
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0U || size > kMaxPresetFileBytes) {
        return false;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    out.resize(static_cast<std::size_t>(size));
    in.read(out.data(), static_cast<std::streamsize>(size));
    return in.good() || in.eof();
}

bool WriteFileAtomic(const std::filesystem::path &target, std::string_view content,
                     std::string &out_error)
{
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    if (ec) {
        out_error = "Failed to create presets directory: " + ec.message();
        return false;
    }

    const std::filesystem::path tmp = target.string() + ".tmp";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        out_error = "Failed to open temporary preset file for writing";
        return false;
    }

    std::size_t written = 0U;
    while (written < content.size()) {
        const ssize_t n = ::write(fd, content.data() + written, content.size() - written);
        if (n <= 0) {
            ::close(fd);
            std::filesystem::remove(tmp, ec);
            out_error = "Failed to write preset file";
            return false;
        }
        written += static_cast<std::size_t>(n);
    }

    (void)::fsync(fd);
    ::close(fd);

    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        out_error = "Failed to atomically commit preset file: " + ec.message();
        return false;
    }
    return true;
}

bool ProjectNodeRecursive(const std::vector<proto::presets::PresetNode> &nodes,
                          std::uint32_t node_idx, int depth, double x, double y, double w, double h,
                          std::vector<std::uint8_t> &visited,
                          std::unordered_set<std::uint32_t> &seen_slots,
                          std::vector<proto::presets::PresetSlotPreview> &out_slots,
                          std::string *diagnostic)
{
    if (depth > kMaxTreeDepth) {
        if (diagnostic) {
            *diagnostic = "Preset BSP tree exceeds maximum depth";
        }
        return false;
    }
    if (node_idx >= nodes.size()) {
        if (diagnostic) {
            *diagnostic = "Preset BSP node child index out of bounds";
        }
        return false;
    }
    if (visited[node_idx] != 0U) {
        if (diagnostic) {
            *diagnostic = "Preset BSP tree contains a cycle or shared child";
        }
        return false;
    }
    visited[node_idx] = 1U;

    const auto &node = nodes[node_idx];
    if (node.kind == proto::presets::PresetNodeKind::Leaf) {
        if (node.slot_id == 0U || !seen_slots.insert(node.slot_id).second) {
            if (diagnostic) {
                *diagnostic = "Preset leaf slot_id must be nonzero and unique";
            }
            return false;
        }
        if (!ValidPresetAppId(node.app_id)) {
            if (diagnostic) {
                *diagnostic = "Preset leaf app_id is empty or invalid";
            }
            return false;
        }
        if (out_slots.size() >= kMaxPresetLeaves) {
            if (diagnostic) {
                *diagnostic = "Preset exceeds maximum leaf slot count";
            }
            return false;
        }
        out_slots.push_back({node.slot_id, node.app_id, x, y, w, h});
        return true;
    }

    if (node.kind != proto::presets::PresetNodeKind::Split) {
        if (diagnostic) {
            *diagnostic = "Unknown preset node kind";
        }
        return false;
    }

    if (node.axis != proto::presets::SplitAxis::Horizontal &&
        node.axis != proto::presets::SplitAxis::Vertical) {
        if (diagnostic) {
            *diagnostic = "Invalid preset split axis";
        }
        return false;
    }
    if (!std::isfinite(node.ratio) || node.ratio < kMinSplitRatio || node.ratio > kMaxSplitRatio) {
        if (diagnostic) {
            *diagnostic = "Preset split ratio must be within [0.15, 0.85]";
        }
        return false;
    }
    if (node.first_child == node.second_child) {
        if (diagnostic) {
            *diagnostic = "Preset split node cannot reference the same child twice";
        }
        return false;
    }

    if (node.axis == proto::presets::SplitAxis::Horizontal) {
        const double left_w = w * node.ratio;
        const double right_w = w - left_w;
        return ProjectNodeRecursive(nodes, node.first_child, depth + 1, x, y, left_w, h, visited,
                                    seen_slots, out_slots, diagnostic) &&
               ProjectNodeRecursive(nodes, node.second_child, depth + 1, x + left_w, y, right_w, h,
                                    visited, seen_slots, out_slots, diagnostic);
    }

    const double top_h = h * node.ratio;
    const double bottom_h = h - top_h;
    return ProjectNodeRecursive(nodes, node.first_child, depth + 1, x, y, w, top_h, visited,
                                seen_slots, out_slots, diagnostic) &&
           ProjectNodeRecursive(nodes, node.second_child, depth + 1, x, y + top_h, w, bottom_h,
                                visited, seen_slots, out_slots, diagnostic);
}

} // namespace

bool ValidPresetId(std::string_view text) noexcept
{
    if (text.empty() || text.size() > kPresetMaxIdLen || text.front() == '_' ||
        text.front() == '.') {
        return false;
    }
    for (const char ch : text) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool ValidPresetAppId(std::string_view text) noexcept
{
    if (text.empty() || text.size() > kPresetMaxIdLen) {
        return false;
    }
    for (const char ch : text) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

std::uint64_t PresetNowEpochMs() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

bool ValidateAndProjectPresetNodes(const std::vector<proto::presets::PresetNode> &nodes,
                                   std::vector<proto::presets::PresetSlotPreview> &out_slots,
                                   std::string *diagnostic)
{
    out_slots.clear();
    if (nodes.empty() || nodes.size() > kMaxPresetNodes) {
        if (diagnostic) {
            *diagnostic = "Preset node list must contain between 1 and 23 nodes";
        }
        return false;
    }

    std::vector<std::uint8_t> visited(nodes.size(), 0U);
    std::unordered_set<std::uint32_t> seen_slots;
    if (!ProjectNodeRecursive(nodes, 0U, 0, 0.0, 0.0, 1.0, 1.0, visited, seen_slots, out_slots,
                              diagnostic)) {
        out_slots.clear();
        return false;
    }

    for (const std::uint8_t v : visited) {
        if (v == 0U) {
            out_slots.clear();
            if (diagnostic) {
                *diagnostic = "Preset BSP tree contains unreachable orphan nodes";
            }
            return false;
        }
    }

    return !out_slots.empty();
}

bool LoadPresetJsonFile(const std::filesystem::path &path, proto::presets::PresetSource source,
                        proto::presets::WorkspacePreset &out_preset, std::string *diagnostic)
{
    std::string text;
    if (!ReadFileBounded(path, text)) {
        if (diagnostic) {
            *diagnostic = "Preset file is unreadable or exceeds size limit";
        }
        return false;
    }

    const auto parsed = nlohmann::json::parse(text, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        if (diagnostic) {
            *diagnostic = "Preset file is not a valid JSON object";
        }
        return false;
    }

    try {
        const auto dto = parsed.get<PresetFileDto>();
        if (!ValidPresetId(dto.id) || dto.name.empty() || dto.name.size() > kPresetMaxNameLen ||
            dto.category.size() > kPresetMaxCategoryLen || dto.icon.size() > kPresetMaxIconLen) {
            if (diagnostic) {
                *diagnostic = "Invalid preset metadata fields";
            }
            return false;
        }

        proto::presets::WorkspacePreset preset;
        preset.id = dto.id;
        preset.name = dto.name;
        preset.category = dto.category.empty() ? std::string(kPresetDefaultCategory) : dto.category;
        preset.icon = dto.icon;
        preset.source = source;
        preset.read_only = (source == proto::presets::PresetSource::System);
        preset.pinned = dto.pinned;
        preset.pin_order = dto.pin_order;
        preset.updated_ms = dto.updated_ms;

        preset.nodes.reserve(dto.nodes.size());
        for (const auto &n : dto.nodes) {
            const auto kind = ParseNodeKind(n.kind);
            if (!kind) {
                if (diagnostic) {
                    *diagnostic = "Unknown preset node kind '" + n.kind + "'";
                }
                return false;
            }
            proto::presets::PresetNode node;
            node.kind = *kind;
            if (*kind == proto::presets::PresetNodeKind::Split) {
                const auto axis = ParseSplitAxis(n.axis);
                if (!axis) {
                    if (diagnostic) {
                        *diagnostic = "Unknown preset split axis '" + n.axis + "'";
                    }
                    return false;
                }
                node.axis = *axis;
                node.ratio = n.ratio;
                node.first_child = n.first_child;
                node.second_child = n.second_child;
            } else {
                node.slot_id = n.slot_id;
                node.app_id = n.app_id;
            }
            preset.nodes.push_back(std::move(node));
        }

        if (!ValidateAndProjectPresetNodes(preset.nodes, preset.slots, diagnostic)) {
            return false;
        }

        out_preset = std::move(preset);
        return true;
    } catch (const std::exception &ex) {
        if (diagnostic) {
            *diagnostic = ex.what();
        }
        return false;
    }
}

bool SavePresetJsonFileAtomic(const std::filesystem::path &target,
                              const proto::presets::WorkspacePreset &preset, std::string &out_error)
{
    PresetFileDto dto;
    dto.id = preset.id;
    dto.name = preset.name;
    dto.category = preset.category;
    dto.icon = preset.icon;
    dto.pinned = preset.pinned;
    dto.pin_order = preset.pin_order;
    dto.updated_ms = preset.updated_ms;
    dto.nodes.reserve(preset.nodes.size());
    for (const auto &node : preset.nodes) {
        PresetNodeFileDto n;
        n.kind = std::string(NodeKindLabel(node.kind));
        n.axis = std::string(SplitAxisLabel(node.axis));
        n.ratio = node.ratio;
        n.first_child = node.first_child;
        n.second_child = node.second_child;
        n.slot_id = node.slot_id;
        n.app_id = node.app_id;
        dto.nodes.push_back(std::move(n));
    }
    const nlohmann::json doc = dto;
    return WriteFileAtomic(target, doc.dump(2) + "\n", out_error);
}

bool LoadPinOverridesJsonFile(const std::filesystem::path &path,
                              std::map<std::string, PresetPinOverride> &out_overrides)
{
    std::string text;
    if (!ReadFileBounded(path, text)) {
        return false;
    }
    const auto parsed = nlohmann::json::parse(text, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return false;
    }
    try {
        const auto dto = parsed.get<OverridesFileDto>();
        for (const auto &[id, ov] : dto.system_pins) {
            if (ValidPresetId(id)) {
                out_overrides[id] = {ov.pinned, ov.pin_order};
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool SavePinOverridesJsonFileAtomic(const std::filesystem::path &target,
                                    const std::map<std::string, PresetPinOverride> &overrides,
                                    std::string &out_error)
{
    OverridesFileDto dto;
    for (const auto &[id, ov] : overrides) {
        dto.system_pins[id] = {ov.pinned, ov.pin_order};
    }
    const nlohmann::json doc = dto;
    return WriteFileAtomic(target, doc.dump(2) + "\n", out_error);
}

} // namespace prism::svc
