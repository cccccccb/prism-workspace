#pragma once

#include "include/core/SkImage.h"
#include "prism/contracts/display_list.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class SkCanvas;

namespace prism::render_skia::detail {

enum class IconPixelMode : std::uint8_t {
    RgbaOriginal = 0,
    SymbolicFourChannel = 1,
};

struct DecodedIcon {
    sk_sp<SkImage> image;
    IconPixelMode mode{IconPixelMode::RgbaOriginal};
};

// Extensible size-aware icon codec hook. Native vector SVG rasterization
// (lunasvg) and preprocessed PNG codecs plug into the same contract.
class IIconCodec {
public:
    virtual ~IIconCodec() = default;
    virtual bool SupportsPath(const std::filesystem::path &path) const noexcept = 0;
    virtual std::optional<DecodedIcon> Decode(const std::filesystem::path &path,
                                              int target_px) const = 0;
};

class IconThemeLoader {
public:
    static constexpr std::size_t kDefaultMaxCacheBytes = 16U * 1024U * 1024U;
    static constexpr std::size_t kDefaultMaxCacheEntries = 512U;
    static constexpr std::size_t kDefaultMaxMissEntries = 256U;

    static IconThemeLoader &Shared();

    IconThemeLoader();

    void RegisterCodec(std::unique_ptr<IIconCodec> codec);
    void AddSearchRoot(std::filesystem::path root);
    void ClearCache();

    // Loads an icon for the requested physical target pixel size.
    std::optional<DecodedIcon> Load(std::string_view icon_theme, std::string_view name,
                                    int target_px);

    std::size_t CachedBytes() const;
    std::size_t CachedEntryCount() const;

private:
    struct IndexEntry {
        bool symbolic{true};
        std::string svg_path;
        std::map<int, std::string> variants;
    };

    struct LoadedTheme {
        std::filesystem::path root;
        std::vector<std::string> inherits;
        std::vector<int> available_sizes;
        std::unordered_map<std::string, IndexEntry> index;
        bool has_json_index{false};
    };

    struct LruEntry {
        std::string key;
        DecodedIcon icon;
        std::size_t bytes{0};
    };

    void InitDefaultSearchRoots();
    std::vector<std::string> BuildThemeChain(std::string_view requested_theme);
    const LoadedTheme *EnsureThemeLoaded(const std::string &theme_name);
    std::optional<std::filesystem::path>
    ResolveInTheme(const LoadedTheme &theme, const std::string &norm_name, int target_px) const;
    std::optional<DecodedIcon> DecodeWithCodecs(const std::filesystem::path &path,
                                                int target_px) const;
    std::optional<DecodedIcon> DecodeAssetCandidate(const std::filesystem::path &base,
                                                    int target_px) const;

    std::optional<DecodedIcon> LookupCacheLocked(const std::string &key);
    bool IsNegativeCachedLocked(const std::string &key);
    void StorePositiveLocked(const std::string &key, const DecodedIcon &icon);
    void StoreNegativeLocked(const std::string &key);
    void ClearCacheLocked() noexcept;

    mutable std::mutex mutex_;
    std::vector<std::unique_ptr<IIconCodec>> codecs_;
    std::vector<std::filesystem::path> search_roots_;
    std::unordered_map<std::string, LoadedTheme> themes_;

    std::list<LruEntry> lru_;
    std::unordered_map<std::string, std::list<LruEntry>::iterator> lru_index_;
    std::size_t cached_bytes_{0};

    std::list<std::string> miss_lru_;
    std::unordered_map<std::string, std::list<std::string>::iterator> miss_index_;
};

void ReplayIcon(SkCanvas *canvas, const contracts::DrawIcon &icon);

} // namespace prism::render_skia::detail
