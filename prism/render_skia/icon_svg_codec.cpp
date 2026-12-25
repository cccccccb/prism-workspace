#include "icon_svg_codec_p.hpp"

#include "include/core/SkImageInfo.h"
#include "include/core/SkPixmap.h"
#include "lunasvg.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <string>
#include <string_view>

namespace prism::render_skia::detail {
namespace {

constexpr std::uintmax_t kMaxIconSvgBytes = 1024U * 1024U;
constexpr int kMinSvgRenderPx = 8;
constexpr int kMaxSvgRenderPx = 512;

constexpr const char *kSymbolicStyleSheet = "svg { color: #000000; }\n"
                                            ".foreground { color: #000000; }\n"
                                            ".error { color: #ff0000 !important; }\n"
                                            ".success { color: #00ff00 !important; }\n"
                                            ".accent { color: #0000ff !important; }\n";

bool IsSymbolicSvgName(std::string_view filename) noexcept
{
    return EndsWithInsensitive(filename, "-symbolic.svg") ||
           EndsWithInsensitive(filename, ".symbolic.svg");
}

class SvgIconCodec final : public IIconCodec {
public:
    bool SupportsPath(const std::filesystem::path &path) const noexcept override
    {
        return EndsWithInsensitive(path.filename().string(), ".svg");
    }

    std::optional<DecodedIcon> Decode(const std::filesystem::path &path,
                                      int target_px) const override
    {
        std::error_code ec;
        const auto file_size = std::filesystem::file_size(path, ec);
        if (ec || file_size == 0U || file_size > kMaxIconSvgBytes) {
            return std::nullopt;
        }

        auto doc = lunasvg::Document::loadFromFile(path.string());
        if (!doc) {
            return std::nullopt;
        }

        const bool symbolic = IsSymbolicSvgName(path.filename().string());
        if (symbolic) {
            doc->applyStyleSheet(kSymbolicStyleSheet);
        }

        const int clamped = std::clamp(target_px, kMinSvgRenderPx, kMaxSvgRenderPx);
        const double src_w = doc->width();
        const double src_h = doc->height();
        int render_w = clamped;
        int render_h = clamped;
        if (src_w > 0.0 && src_h > 0.0 && std::abs(src_w - src_h) > 1e-3) {
            const double aspect = src_w / src_h;
            if (aspect >= 1.0) {
                render_h = std::max(1, static_cast<int>(std::lround(clamped / aspect)));
            } else {
                render_w = std::max(1, static_cast<int>(std::lround(clamped * aspect)));
            }
        }

        lunasvg::Bitmap bitmap = doc->renderToBitmap(render_w, render_h, 0x00000000U);
        if (bitmap.isNull() || bitmap.width() <= 0 || bitmap.height() <= 0) {
            return std::nullopt;
        }

        bitmap.convertToRGBA();

        const SkImageInfo info = SkImageInfo::Make(bitmap.width(), bitmap.height(),
                                                   kRGBA_8888_SkColorType, kUnpremul_SkAlphaType);
        const SkPixmap pixmap(info, bitmap.data(), static_cast<std::size_t>(bitmap.stride()));
        sk_sp<SkImage> image = SkImages::RasterFromPixmapCopy(pixmap);
        if (!image) {
            return std::nullopt;
        }

        return DecodedIcon{std::move(image), symbolic ? IconPixelMode::SymbolicFourChannel
                                                      : IconPixelMode::RgbaOriginal};
    }
};

} // namespace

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

std::unique_ptr<IIconCodec> CreateSvgIconCodec()
{
    return std::make_unique<SvgIconCodec>();
}

} // namespace prism::render_skia::detail
