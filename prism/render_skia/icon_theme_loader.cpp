#include "icon_theme_loader.hpp"
#include "prism/render_skia/raster_renderer.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "prism/runtime/png_codec.hpp"
#include "render_geometry_p.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <set>
#include <utility>

namespace prism::render_skia::detail {
namespace {

constexpr std::size_t kMaxIconPngBytes = 4U * 1024U * 1024U;
constexpr int kStandardBucket = 24;
constexpr int kHiDpiBucket = 48;
constexpr std::string_view kDefaultIconTheme = "prism-default";
constexpr std::string_view kFallbackIconTheme = "hicolor";
constexpr std::string_view kAssetPrefix = "asset:";

struct IconIndexEntryDto {
    bool symbolic{true};
    std::unordered_map<std::string, std::string> variants;
};

struct IconThemeIndexDto {
    std::string theme;
    std::vector<int> sizes;
    std::unordered_map<std::string, IconIndexEntryDto> icons;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(IconIndexEntryDto, symbolic, variants)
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

int SelectSizeBucket(double logical_size) noexcept
{
    return logical_size > 24.0 ? 48 : 24;
}

bool EndsWithInsensitive(std::string_view text, std::string_view suffix) noexcept
{
    if (text.size() < suffix.size()) {
        return false;
    }
    const std::string_view tail = text.substr(text.size() - suffix.size());
    for (std::size_t i = 0; i < suffix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(tail[i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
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

    std::optional<DecodedIcon> Decode(const std::filesystem::path &path) const override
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

    std::optional<DecodedIcon> Decode(const std::filesystem::path &path) const override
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
    cache_.clear();
}

void IconThemeLoader::AddSearchRoot(std::filesystem::path root)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!root.empty() &&
        std::find(search_roots_.begin(), search_roots_.end(), root) == search_roots_.end()) {
        search_roots_.insert(search_roots_.begin(), std::move(root));
        themes_.clear();
        cache_.clear();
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

        const std::filesystem::path json_path = dir / "icon-theme.index.json";
        if (std::filesystem::is_regular_file(json_path, ec) && !ec) {
            try {
                std::ifstream in(json_path);
                const auto parsed = nlohmann::json::parse(in).get<IconThemeIndexDto>();
                for (const auto &[icon_name, dto] : parsed.icons) {
                    IndexEntry entry;
                    entry.symbolic = dto.symbolic;
                    for (const auto &[size_str, rel_path] : dto.variants) {
                        entry.variants.emplace(std::stoi(size_str), rel_path);
                    }
                    loaded.index.emplace(NormalizeIconName(icon_name), std::move(entry));
                }
                loaded.has_json_index = true;
            } catch (...) {
                loaded.has_json_index = false;
            }
        }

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
                                                                     int bucket_size) const
{
    if (theme.has_json_index) {
        const auto found = theme.index.find(norm_name);
        if (found != theme.index.end()) {
            const auto &variants = found->second.variants;
            if (const auto exact = variants.find(bucket_size); exact != variants.end()) {
                return theme.root / exact->second;
            }
            if (!variants.empty()) {
                return theme.root / variants.begin()->second;
            }
        }
    }

    static constexpr std::array<std::string_view, 4> kSubdirs = {"symbolic", "actions", "status",
                                                                 "apps"};
    const std::string size_dir = std::to_string(bucket_size) + "x" + std::to_string(bucket_size);
    const std::array<std::string, 3> candidates = {
        norm_name + "-symbolic.symbolic.png",
        norm_name + ".symbolic.png",
        norm_name + ".png",
    };

    std::error_code ec;
    for (const auto subdir : kSubdirs) {
        for (const auto &file : candidates) {
            const std::filesystem::path full = theme.root / size_dir / subdir / file;
            if (std::filesystem::is_regular_file(full, ec) && !ec) {
                return full;
            }
        }
    }
    return std::nullopt;
}

std::optional<DecodedIcon>
IconThemeLoader::DecodeWithCodecs(const std::filesystem::path &path) const
{
    for (const auto &codec : codecs_) {
        if (codec->SupportsPath(path)) {
            if (auto decoded = codec->Decode(path)) {
                return decoded;
            }
        }
    }
    return std::nullopt;
}

std::optional<DecodedIcon> IconThemeLoader::DecodeAssetCandidate(const std::filesystem::path &base,
                                                                 int bucket) const
{
    std::error_code ec;
    if (base.extension() == ".svg") {
        const std::string stem = base.stem().string();
        const std::filesystem::path dir = base.parent_path();
        const int other = (bucket == kHiDpiBucket) ? kStandardBucket : kHiDpiBucket;
        for (const int size_b : {bucket, other}) {
            const std::string bdir = std::to_string(size_b) + "x" + std::to_string(size_b);
            for (const std::string_view suffix : {".symbolic.png", ".png"}) {
                const auto cand = dir / bdir / (stem + std::string(suffix));
                if (std::filesystem::is_regular_file(cand, ec)) {
                    if (auto decoded = DecodeWithCodecs(cand)) {
                        return decoded;
                    }
                }
            }
        }
    }
    if (std::filesystem::is_regular_file(base, ec)) {
        return DecodeWithCodecs(base);
    }
    return std::nullopt;
}

std::optional<DecodedIcon> IconThemeLoader::Load(std::string_view icon_theme, std::string_view name,
                                                 double logical_size)
{
    if (name.empty()) {
        return std::nullopt;
    }

    const int bucket = SelectSizeBucket(logical_size);
    const std::string theme_key(icon_theme.empty() ? kDefaultIconTheme : icon_theme);

    if (name.starts_with(kAssetPrefix)) {
        const std::filesystem::path raw_path(name.substr(kAssetPrefix.size()));
        const std::string key = "asset|" + raw_path.string() + "|" + std::to_string(bucket);
        std::lock_guard<std::mutex> lock(mutex_);
        if (const auto it = cache_.find(key); it != cache_.end()) {
            return it->second;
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
        cache_.emplace(key, decoded);
        return decoded;
    }

    const std::string norm = NormalizeIconName(name);
    const std::string cache_key = theme_key + "|" + norm + "|" + std::to_string(bucket);

    std::lock_guard<std::mutex> lock(mutex_);
    if (const auto it = cache_.find(cache_key); it != cache_.end()) {
        return it->second;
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
        if (auto decoded = DecodeWithCodecs(*path)) {
            cache_.emplace(cache_key, decoded);
            return decoded;
        }
    }

    cache_.emplace(cache_key, std::nullopt);
    return std::nullopt;
}

void ReplayIcon(SkCanvas *canvas, const contracts::DrawIcon &icon)
{
    if (!canvas || icon.bounds.width <= 0.0 || icon.bounds.height <= 0.0) {
        return;
    }

    const double side = std::min(icon.bounds.width, icon.bounds.height);
    const SkRect dest =
        SkRect::MakeXYWH(static_cast<SkScalar>(icon.bounds.x + (icon.bounds.width - side) * 0.5),
                         static_cast<SkScalar>(icon.bounds.y + (icon.bounds.height - side) * 0.5),
                         static_cast<SkScalar>(side), static_cast<SkScalar>(side));

    const auto decoded = IconThemeLoader::Shared().Load(icon.icon_theme, icon.name, side);
    if (!decoded || !decoded->image) {
        return;
    }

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
