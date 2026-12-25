#include "icon_theme_loader.hpp"
#include "icon_svg_codec_p.hpp"
#include "prism/render_skia/raster_renderer.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "prism/runtime/png_codec.hpp"
#include "render_geometry_p.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <set>
#include <utility>

namespace prism::render_skia::detail {
namespace {

constexpr std::size_t kMaxIconPngBytes = 4U * 1024U * 1024U;
constexpr std::string_view kDefaultIconTheme = "prism-default";
constexpr std::string_view kFallbackIconTheme = "hicolor";
constexpr std::string_view kAssetPrefix = "asset:";

constexpr std::array<int, 11> kPhysicalSizeLadder = {
    16, 20, 24, 32, 40, 48, 64, 96, 128, 192, 256,
};

struct IconIndexEntryDto {
    bool symbolic{true};
    std::string svg;
    std::unordered_map<std::string, std::string> variants;
};

struct IconThemeIndexDto {
    std::string theme;
    std::vector<int> sizes;
    std::unordered_map<std::string, IconIndexEntryDto> icons;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(IconIndexEntryDto, symbolic, svg, variants)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(IconThemeIndexDto, theme, sizes, icons)

std::string NormalizeIconName(std::string_view raw)
{
    std::string out(raw);
    for (char &ch : out) {
        if (ch == '_') {
            ch = '-';
        }
    }
    return out;
}

int QuantizePhysicalSize(double physical_px) noexcept
{
    const int needed = std::max(1, static_cast<int>(std::ceil(physical_px)));
    for (const int step : kPhysicalSizeLadder) {
        if (step >= needed) {
            return step;
        }
    }
    return kPhysicalSizeLadder.back();
}

double ExtractCanvasScale(const SkCanvas &canvas) noexcept
{
    const SkMatrix m = canvas.getTotalMatrix();
    const double sx =
        std::hypot(static_cast<double>(m.getScaleX()), static_cast<double>(m.getSkewY()));
    const double sy =
        std::hypot(static_cast<double>(m.getSkewX()), static_cast<double>(m.getScaleY()));
    const double scale = std::max(sx, sy);
    if (!std::isfinite(scale) || scale <= 0.0) {
        return 1.0;
    }
    return std::clamp(scale, 0.5, 4.0);
}

bool IsSafeRelativeSubpath(std::string_view rel) noexcept
{
    if (rel.empty() || rel.front() == '/' || rel.front() == '\\') {
        return false;
    }
    const std::filesystem::path p(rel);
    if (p.is_absolute()) {
        return false;
    }
    for (const auto &part : p) {
        if (part == "..") {
            return false;
        }
    }
    return true;
}

std::size_t EstimateImageBytes(const DecodedIcon &icon) noexcept
{
    if (!icon.image) {
        return 0U;
    }
    const auto w = static_cast<std::size_t>(std::max(0, icon.image->width()));
    const auto h = static_cast<std::size_t>(std::max(0, icon.image->height()));
    return w * h * 4U;
}

sk_sp<SkImage> MakeUnpremulSkImage(const runtime::DecodedImage &decoded)
{
    const SkImageInfo info =
        SkImageInfo::Make(static_cast<int>(decoded.width), static_cast<int>(decoded.height),
                          kRGBA_8888_SkColorType, kUnpremul_SkAlphaType);
    const SkPixmap pixmap(info, decoded.rgba.data(), static_cast<std::size_t>(decoded.width) * 4U);
    return SkImages::RasterFromPixmapCopy(pixmap);
}

class SymbolicPngCodec final : public IIconCodec {
public:
    bool SupportsPath(const std::filesystem::path &path) const noexcept override
    {
        const std::string name = path.filename().string();
        return EndsWithInsensitive(name, ".symbolic.png") ||
               EndsWithInsensitive(name, "-symbolic.png");
    }

    std::optional<DecodedIcon> Decode(const std::filesystem::path &path, int) const override
    {
        const auto decoded = runtime::DecodePngBounded(path.string(), kMaxIconPngBytes);
        if (!decoded) {
            return std::nullopt;
        }
        auto image = MakeUnpremulSkImage(*decoded);
        if (!image) {
            return std::nullopt;
        }
        return DecodedIcon{std::move(image), IconPixelMode::SymbolicFourChannel};
    }
};

class RgbaPngCodec final : public IIconCodec {
public:
    bool SupportsPath(const std::filesystem::path &path) const noexcept override
    {
        return EndsWithInsensitive(path.filename().string(), ".png");
    }

    std::optional<DecodedIcon> Decode(const std::filesystem::path &path, int) const override
    {
        const auto decoded = runtime::DecodePngBounded(path.string(), kMaxIconPngBytes);
        if (!decoded) {
            return std::nullopt;
        }
        auto image = MakeUnpremulSkImage(*decoded);
        if (!image) {
            return std::nullopt;
        }
        return DecodedIcon{std::move(image), IconPixelMode::RgbaOriginal};
    }
};

std::optional<int> ParseSquareSizeDirName(std::string_view name) noexcept
{
    const std::size_t sep = name.find('x');
    if (sep == std::string_view::npos || sep == 0U || sep + 1U >= name.size()) {
        return std::nullopt;
    }
    const std::string_view left = name.substr(0, sep);
    const std::string_view right = name.substr(sep + 1U);
    if (left != right) {
        return std::nullopt;
    }
    int value = 0;
    for (const char ch : left) {
        if (!std::isdigit(static_cast<unsigned char>(ch))) {
            return std::nullopt;
        }
        value = value * 10 + (ch - '0');
        if (value > 1024) {
            return std::nullopt;
        }
    }
    return value > 0 ? std::optional<int>(value) : std::nullopt;
}

std::vector<int> DiscoverThemeSizes(const std::filesystem::path &theme_dir,
                                    const std::vector<int> &index_sizes)
{
    std::set<int> sizes;
    for (const int s : index_sizes) {
        if (s > 0 && s <= 1024) {
            sizes.insert(s);
        }
    }

    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(theme_dir, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_directory(ec)) {
            continue;
        }
        if (const auto parsed = ParseSquareSizeDirName(entry.path().filename().string())) {
            sizes.insert(*parsed);
        }
    }

    return std::vector<int>(sizes.begin(), sizes.end());
}

std::vector<int> OrderBucketsForTarget(const std::vector<int> &sorted_sizes, int target_px)
{
    std::vector<int> ordered;
    ordered.reserve(sorted_sizes.size());

    // First prefer the smallest size >= target_px (sharp downscale, no upscale blur).
    for (const int sz : sorted_sizes) {
        if (sz >= target_px) {
            ordered.push_back(sz);
        }
    }
    // Fall back to smaller sizes in descending order (closest available resolution).
    for (auto it = sorted_sizes.rbegin(); it != sorted_sizes.rend(); ++it) {
        if (*it < target_px) {
            ordered.push_back(*it);
        }
    }
    return ordered;
}

std::vector<std::string> ParseInheritsList(const std::filesystem::path &index_theme_path)
{
    std::vector<std::string> result;
    std::ifstream in(index_theme_path);
    if (!in) {
        return result;
    }

    std::string line;
    while (std::getline(in, line)) {
        if (!line.starts_with("Inherits=")) {
            continue;
        }
        std::string_view rest(line);
        rest.remove_prefix(9);
        std::size_t pos = 0;
        while (pos <= rest.size()) {
            const std::size_t comma = rest.find(',', pos);
            std::string_view item = (comma == std::string_view::npos)
                                        ? rest.substr(pos)
                                        : rest.substr(pos, comma - pos);
            while (!item.empty() && std::isspace(static_cast<unsigned char>(item.front()))) {
                item.remove_prefix(1);
            }
            while (!item.empty() && std::isspace(static_cast<unsigned char>(item.back()))) {
                item.remove_suffix(1);
            }
            if (!item.empty()) {
                result.emplace_back(item);
            }
            if (comma == std::string_view::npos) {
                break;
            }
            pos = comma + 1;
        }
        break;
    }
    return result;
}

sk_sp<SkColorFilter> MakeFourChannelSymbolicFilter(const contracts::IconPalette &palette)
{
    const float fr = static_cast<float>(palette.foreground.r) / 255.0f;
    const float fg = static_cast<float>(palette.foreground.g) / 255.0f;
    const float fb = static_cast<float>(palette.foreground.b) / 255.0f;
    const float fa = static_cast<float>(palette.foreground.a) / 255.0f;

    const float er = static_cast<float>(palette.error.r) / 255.0f;
    const float eg = static_cast<float>(palette.error.g) / 255.0f;
    const float eb = static_cast<float>(palette.error.b) / 255.0f;

    const float sr = static_cast<float>(palette.success.r) / 255.0f;
    const float sg = static_cast<float>(palette.success.g) / 255.0f;
    const float sb = static_cast<float>(palette.success.b) / 255.0f;

    const float cr = static_cast<float>(palette.accent.r) / 255.0f;
    const float cg = static_cast<float>(palette.accent.g) / 255.0f;
    const float cb = static_cast<float>(palette.accent.b) / 255.0f;

    // SkColorFilters::Matrix operates on unpremultiplied RGBA in [0, 1].
    // Placing foreground in the translation column guarantees exact anti-aliased
    // coverage on premultiplied compositing: out.rgb = lerp(F, {E,S,C}, {R,G,B}), out.a = A * F.a.
    const float matrix[20] = {
        er - fr, sr - fr, cr - fr, 0.0f, fr, eg - fg, sg - fg, cg - fg, 0.0f, fg,
        eb - fb, sb - fb, cb - fb, 0.0f, fb, 0.0f,    0.0f,    0.0f,    fa,   0.0f,
    };
    return SkColorFilters::Matrix(matrix);
}

void AppendUniqueRoot(std::vector<std::filesystem::path> &roots, std::filesystem::path candidate)
{
    if (candidate.empty()) {
        return;
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(candidate, ec) || ec) {
        return;
    }
    for (const auto &existing : roots) {
        if (existing == candidate) {
            return;
        }
    }
    roots.push_back(std::move(candidate));
}

} // namespace

IconThemeLoader &IconThemeLoader::Shared()
{
    static IconThemeLoader instance;
    return instance;
}

IconThemeLoader::IconThemeLoader()
{
    codecs_.push_back(CreateSvgIconCodec());
    codecs_.push_back(std::make_unique<SymbolicPngCodec>());
    codecs_.push_back(std::make_unique<RgbaPngCodec>());
    InitDefaultSearchRoots();
}

void IconThemeLoader::RegisterCodec(std::unique_ptr<IIconCodec> codec)
{
    if (!codec) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    codecs_.push_back(std::move(codec));
    ClearCacheLocked();
}

void IconThemeLoader::AddSearchRoot(std::filesystem::path root)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!root.empty() &&
        std::find(search_roots_.begin(), search_roots_.end(), root) == search_roots_.end()) {
        search_roots_.insert(search_roots_.begin(), std::move(root));
        themes_.clear();
        ClearCacheLocked();
    }
}

void IconThemeLoader::ClearCache()
{
    std::lock_guard<std::mutex> lock(mutex_);
    ClearCacheLocked();
}

std::size_t IconThemeLoader::CachedBytes() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return cached_bytes_;
}

std::size_t IconThemeLoader::CachedEntryCount() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return lru_.size();
}

void IconThemeLoader::ClearCacheLocked() noexcept
{
    lru_.clear();
    lru_index_.clear();
    cached_bytes_ = 0U;
    miss_lru_.clear();
    miss_index_.clear();
}

std::optional<DecodedIcon> IconThemeLoader::LookupCacheLocked(const std::string &key)
{
    const auto it = lru_index_.find(key);
    if (it == lru_index_.end()) {
        return std::nullopt;
    }
    lru_.splice(lru_.begin(), lru_, it->second);
    return it->second->icon;
}

bool IconThemeLoader::IsNegativeCachedLocked(const std::string &key)
{
    const auto it = miss_index_.find(key);
    if (it == miss_index_.end()) {
        return false;
    }
    miss_lru_.splice(miss_lru_.begin(), miss_lru_, it->second);
    return true;
}

void IconThemeLoader::StorePositiveLocked(const std::string &key, const DecodedIcon &icon)
{
    if (const auto miss_it = miss_index_.find(key); miss_it != miss_index_.end()) {
        miss_lru_.erase(miss_it->second);
        miss_index_.erase(miss_it);
    }

    const std::size_t bytes = EstimateImageBytes(icon);
    if (const auto it = lru_index_.find(key); it != lru_index_.end()) {
        cached_bytes_ -= it->second->bytes;
        it->second->icon = icon;
        it->second->bytes = bytes;
        cached_bytes_ += bytes;
        lru_.splice(lru_.begin(), lru_, it->second);
    } else {
        lru_.push_front(LruEntry{key, icon, bytes});
        lru_index_.emplace(key, lru_.begin());
        cached_bytes_ += bytes;
    }

    while (lru_.size() > 1U &&
           (cached_bytes_ > kDefaultMaxCacheBytes || lru_.size() > kDefaultMaxCacheEntries)) {
        const auto &victim = lru_.back();
        cached_bytes_ -= victim.bytes;
        lru_index_.erase(victim.key);
        lru_.pop_back();
    }
}

void IconThemeLoader::StoreNegativeLocked(const std::string &key)
{
    if (const auto it = miss_index_.find(key); it != miss_index_.end()) {
        miss_lru_.splice(miss_lru_.begin(), miss_lru_, it->second);
        return;
    }

    miss_lru_.push_front(key);
    miss_index_.emplace(key, miss_lru_.begin());
    while (miss_lru_.size() > kDefaultMaxMissEntries) {
        miss_index_.erase(miss_lru_.back());
        miss_lru_.pop_back();
    }
}

void IconThemeLoader::InitDefaultSearchRoots()
{
    if (const char *xdg_data = std::getenv("XDG_DATA_HOME"); xdg_data && *xdg_data) {
        AppendUniqueRoot(search_roots_, std::filesystem::path(xdg_data) / "prism/icons");
        AppendUniqueRoot(search_roots_, std::filesystem::path(xdg_data) / "icons");
    } else if (const char *home = std::getenv("HOME"); home && *home) {
        AppendUniqueRoot(search_roots_, std::filesystem::path(home) / ".local/share/prism/icons");
        AppendUniqueRoot(search_roots_, std::filesystem::path(home) / ".local/share/icons");
    }

    if (const char *icon_root = std::getenv("PRISM_ICON_ROOT"); icon_root && *icon_root) {
        AppendUniqueRoot(search_roots_, std::filesystem::path(icon_root));
    }
    if (const char *asset_root = std::getenv("PRISM_ASSET_ROOT"); asset_root && *asset_root) {
        AppendUniqueRoot(search_roots_, std::filesystem::path(asset_root) / "icons");
    }

    std::error_code ec;
    const auto exe = std::filesystem::canonical("/proc/self/exe", ec);
    if (!ec) {
        AppendUniqueRoot(search_roots_, exe.parent_path().parent_path() / "share/prism/icons");
    }
    AppendUniqueRoot(search_roots_, std::filesystem::path("share/prism/icons"));
    AppendUniqueRoot(search_roots_, std::filesystem::path("resources/icons"));
    AppendUniqueRoot(search_roots_, std::filesystem::path("/usr/share/prism/icons"));
    AppendUniqueRoot(search_roots_, std::filesystem::path("/usr/share/icons"));
}

const IconThemeLoader::LoadedTheme *IconThemeLoader::EnsureThemeLoaded(const std::string &name)
{
    if (!IsSafeRelativeSubpath(name) || name.find('/') != std::string::npos ||
        name.find('\\') != std::string::npos) {
        return nullptr;
    }
    if (const auto it = themes_.find(name); it != themes_.end()) {
        return &it->second;
    }

    for (const auto &root : search_roots_) {
        const std::filesystem::path dir = root / name;
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec) || ec) {
            continue;
        }

        LoadedTheme loaded;
        loaded.root = dir;
        loaded.inherits = ParseInheritsList(dir / "index.theme");

        std::vector<int> index_sizes;
        const std::filesystem::path json_path = dir / "icon-theme.index.json";
        if (std::filesystem::is_regular_file(json_path, ec) && !ec) {
            try {
                std::ifstream in(json_path);
                const auto parsed = nlohmann::json::parse(in).get<IconThemeIndexDto>();
                index_sizes = parsed.sizes;
                for (const auto &[icon_name, dto] : parsed.icons) {
                    IndexEntry entry;
                    entry.symbolic = dto.symbolic;
                    if (IsSafeRelativeSubpath(dto.svg)) {
                        entry.svg_path = dto.svg;
                    }
                    for (const auto &[size_str, rel_path] : dto.variants) {
                        if (IsSafeRelativeSubpath(rel_path)) {
                            entry.variants.emplace(std::stoi(size_str), rel_path);
                        }
                    }
                    loaded.index.emplace(NormalizeIconName(icon_name), std::move(entry));
                }
                loaded.has_json_index = true;
            } catch (...) {
                loaded.index.clear();
                index_sizes.clear();
                loaded.has_json_index = false;
            }
        }
        loaded.available_sizes = DiscoverThemeSizes(dir, index_sizes);

        const auto [inserted, _] = themes_.emplace(name, std::move(loaded));
        return &inserted->second;
    }

    return nullptr;
}

std::vector<std::string> IconThemeLoader::BuildThemeChain(std::string_view requested_theme)
{
    std::vector<std::string> chain;
    std::set<std::string> visited;

    std::vector<std::string> queue;
    if (!requested_theme.empty()) {
        queue.emplace_back(requested_theme);
    }
    queue.emplace_back(kDefaultIconTheme);
    queue.emplace_back(kFallbackIconTheme);

    for (std::size_t cursor = 0; cursor < queue.size(); ++cursor) {
        const std::string current = queue[cursor];
        if (!visited.insert(current).second) {
            continue;
        }
        chain.push_back(current);
        if (const auto *loaded = EnsureThemeLoaded(current)) {
            for (const auto &parent : loaded->inherits) {
                if (!visited.contains(parent)) {
                    queue.push_back(parent);
                }
            }
        }
    }
    return chain;
}

std::optional<std::filesystem::path> IconThemeLoader::ResolveInTheme(const LoadedTheme &theme,
                                                                     const std::string &norm_name,
                                                                     int target_px) const
{
    std::error_code ec;

    if (theme.has_json_index) {
        const auto found = theme.index.find(norm_name);
        if (found != theme.index.end()) {
            const auto &entry = found->second;
            if (!entry.svg_path.empty()) {
                const auto full_svg = theme.root / entry.svg_path;
                if (std::filesystem::is_regular_file(full_svg, ec) && !ec) {
                    return full_svg;
                }
            }
            if (!entry.variants.empty()) {
                const auto ge = entry.variants.lower_bound(target_px);
                if (ge != entry.variants.end()) {
                    return theme.root / ge->second;
                }
                return theme.root / entry.variants.rbegin()->second;
            }
        }
    }

    static constexpr std::array<std::string_view, 4> kSubdirs = {"symbolic", "actions", "status",
                                                                 "apps"};
    const std::array<std::string, 2> svg_candidates = {
        norm_name + "-symbolic.svg",
        norm_name + ".svg",
    };

    for (const auto subdir : kSubdirs) {
        for (const auto &file : svg_candidates) {
            const auto scalable = theme.root / "scalable" / subdir / file;
            if (std::filesystem::is_regular_file(scalable, ec) && !ec) {
                return scalable;
            }
            const auto direct = theme.root / subdir / file;
            if (std::filesystem::is_regular_file(direct, ec) && !ec) {
                return direct;
            }
        }
    }

    const std::array<std::string, 3> png_candidates = {
        norm_name + "-symbolic.symbolic.png",
        norm_name + ".symbolic.png",
        norm_name + ".png",
    };

    const auto ordered_sizes = OrderBucketsForTarget(theme.available_sizes, target_px);
    for (const int sz : ordered_sizes) {
        const std::string size_dir = std::to_string(sz) + "x" + std::to_string(sz);
        for (const auto subdir : kSubdirs) {
            for (const auto &file : png_candidates) {
                const auto full = theme.root / size_dir / subdir / file;
                if (std::filesystem::is_regular_file(full, ec) && !ec) {
                    return full;
                }
            }
        }
    }

    return std::nullopt;
}

std::optional<DecodedIcon> IconThemeLoader::DecodeWithCodecs(const std::filesystem::path &path,
                                                             int target_px) const
{
    for (const auto &codec : codecs_) {
        if (codec->SupportsPath(path)) {
            if (auto decoded = codec->Decode(path, target_px)) {
                return decoded;
            }
        }
    }
    return std::nullopt;
}

std::optional<DecodedIcon> IconThemeLoader::DecodeAssetCandidate(const std::filesystem::path &base,
                                                                 int target_px) const
{
    std::error_code ec;
    if (std::filesystem::is_regular_file(base, ec) && !ec) {
        if (auto decoded = DecodeWithCodecs(base, target_px)) {
            return decoded;
        }
    }

    if (base.extension() == ".svg") {
        const std::string stem = base.stem().string();
        const std::filesystem::path dir = base.parent_path();
        const auto sizes = DiscoverThemeSizes(dir, {});
        for (const int size_b : OrderBucketsForTarget(sizes, target_px)) {
            const std::string bdir = std::to_string(size_b) + "x" + std::to_string(size_b);
            for (const std::string_view suffix : {".symbolic.png", ".png"}) {
                const auto cand = dir / bdir / (stem + std::string(suffix));
                if (std::filesystem::is_regular_file(cand, ec) && !ec) {
                    if (auto decoded = DecodeWithCodecs(cand, target_px)) {
                        return decoded;
                    }
                }
            }
        }
    }
    return std::nullopt;
}

std::optional<DecodedIcon> IconThemeLoader::Load(std::string_view icon_theme, std::string_view name,
                                                 int target_px)
{
    if (name.empty()) {
        return std::nullopt;
    }

    const int bucket = QuantizePhysicalSize(static_cast<double>(std::max(1, target_px)));
    const std::string theme_key(icon_theme.empty() ? kDefaultIconTheme : icon_theme);

    if (name.starts_with(kAssetPrefix)) {
        const std::filesystem::path raw_path(name.substr(kAssetPrefix.size()));
        const std::string key = "asset|" + raw_path.string() + "|" + std::to_string(bucket);
        std::lock_guard<std::mutex> lock(mutex_);
        if (auto hit = LookupCacheLocked(key)) {
            return hit;
        }
        if (IsNegativeCachedLocked(key)) {
            return std::nullopt;
        }

        std::optional<DecodedIcon> decoded;
        if (raw_path.is_absolute()) {
            decoded = DecodeAssetCandidate(raw_path, bucket);
        } else {
            for (const auto &root : search_roots_) {
                if (decoded = DecodeAssetCandidate(root / raw_path, bucket); decoded) {
                    break;
                }
            }
            if (!decoded) {
                decoded = DecodeAssetCandidate(raw_path, bucket);
            }
        }

        if (decoded) {
            StorePositiveLocked(key, *decoded);
        } else {
            StoreNegativeLocked(key);
        }
        return decoded;
    }

    const std::string norm = NormalizeIconName(name);
    const std::string cache_key = theme_key + "|" + norm + "|" + std::to_string(bucket);

    std::lock_guard<std::mutex> lock(mutex_);
    if (auto hit = LookupCacheLocked(cache_key)) {
        return hit;
    }
    if (IsNegativeCachedLocked(cache_key)) {
        return std::nullopt;
    }

    const auto chain = BuildThemeChain(theme_key);
    for (const auto &candidate_theme : chain) {
        const auto *loaded = EnsureThemeLoaded(candidate_theme);
        if (!loaded) {
            continue;
        }
        const auto path = ResolveInTheme(*loaded, norm, bucket);
        if (!path) {
            continue;
        }
        if (auto decoded = DecodeWithCodecs(*path, bucket)) {
            StorePositiveLocked(cache_key, *decoded);
            return decoded;
        }
    }

    StoreNegativeLocked(cache_key);
    return std::nullopt;
}

void ReplayIcon(SkCanvas *canvas, const contracts::DrawIcon &icon)
{
    if (!canvas || icon.bounds.width <= 0.0 || icon.bounds.height <= 0.0) {
        return;
    }

    const double side = std::min(icon.bounds.width, icon.bounds.height);
    const double scale = ExtractCanvasScale(*canvas);
    const int physical_px = QuantizePhysicalSize(side * scale);

    const auto decoded = IconThemeLoader::Shared().Load(icon.icon_theme, icon.name, physical_px);
    if (!decoded || !decoded->image) {
        return;
    }

    double draw_w = side;
    double draw_h = side;
    const int img_w = decoded->image->width();
    const int img_h = decoded->image->height();
    if (img_w > 0 && img_h > 0 && img_w != img_h) {
        const double sx = icon.bounds.width / static_cast<double>(img_w);
        const double sy = icon.bounds.height / static_cast<double>(img_h);
        const double fit = std::min(sx, sy);
        draw_w = static_cast<double>(img_w) * fit;
        draw_h = static_cast<double>(img_h) * fit;
    }

    const SkRect dest =
        SkRect::MakeXYWH(static_cast<SkScalar>(icon.bounds.x + (icon.bounds.width - draw_w) * 0.5),
                         static_cast<SkScalar>(icon.bounds.y + (icon.bounds.height - draw_h) * 0.5),
                         static_cast<SkScalar>(draw_w), static_cast<SkScalar>(draw_h));

    SkPaint paint;
    paint.setAntiAlias(true);
    if (decoded->mode == IconPixelMode::SymbolicFourChannel) {
        paint.setColorFilter(MakeFourChannelSymbolicFilter(icon.palette));
    }

    canvas->drawImageRect(decoded->image.get(), dest,
                          SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear), &paint);
}

} // namespace prism::render_skia::detail

namespace prism::render_skia {
void AddIconSearchRoot(std::filesystem::path root)
{
    detail::IconThemeLoader::Shared().AddSearchRoot(std::move(root));
}
} // namespace prism::render_skia
