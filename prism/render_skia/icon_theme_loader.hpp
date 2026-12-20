#pragma once

#include "include/core/SkImage.h"
#include "prism/contracts/display_list.hpp"

#include <cstdint>
#include <filesystem>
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

// Extensible icon codec hook. Build-time preprocessed PNG codecs are registered
// by default; future codecs (such as a cached runtime SVG decoder) can plug in
// without altering DisplayList, Scene, or replay callers.
class IIconCodec {
public:
    virtual ~IIconCodec() = default;
    virtual bool SupportsPath(const std::filesystem::path &path) const noexcept = 0;
    virtual std::optional<DecodedIcon> Decode(const std::filesystem::path &path) const = 0;
};

class IconThemeLoader {
public:
    static IconThemeLoader &Shared();

    IconThemeLoader();

    void RegisterCodec(std::unique_ptr<IIconCodec> codec);
    void AddSearchRoot(std::filesystem::path root);

    std::optional<DecodedIcon> Load(std::string_view icon_theme, std::string_view name,
                                    double logical_size);

private:
    struct IndexEntry {
        bool symbolic{true};
        std::unordered_map<int, std::string> variants;
    };

    struct LoadedTheme {
        std::filesystem::path root;
        std::vector<std::string> inherits;
        std::unordered_map<std::string, IndexEntry> index;
        bool has_json_index{false};
    };

    void InitDefaultSearchRoots();
    std::vector<std::string> BuildThemeChain(std::string_view requested_theme);
    const LoadedTheme *EnsureThemeLoaded(const std::string &theme_name);
    std::optional<std::filesystem::path>
    ResolveInTheme(const LoadedTheme &theme, const std::string &norm_name, int bucket_size) const;
    std::optional<DecodedIcon> DecodeWithCodecs(const std::filesystem::path &path) const;
    std::optional<DecodedIcon> DecodeAssetCandidate(const std::filesystem::path &base,
                                                    int bucket) const;

    std::mutex mutex_;
    std::vector<std::unique_ptr<IIconCodec>> codecs_;
    std::vector<std::filesystem::path> search_roots_;
    std::unordered_map<std::string, LoadedTheme> themes_;
    std::unordered_map<std::string, std::optional<DecodedIcon>> cache_;
};

void ReplayIcon(SkCanvas *canvas, const contracts::DrawIcon &icon);

} // namespace prism::render_skia::detail
