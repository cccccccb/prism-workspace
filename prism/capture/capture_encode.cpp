#include "capture_encode_p.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <iomanip>
#include <png.h>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

#ifdef PRISM_CAPTURE_HAS_TURBOJPEG
#include <turbojpeg.h>
#endif

namespace prism::capture {

namespace {

constexpr std::uint32_t kMinDownscaleWidth = 64U;
constexpr std::uint32_t kMaxDownscaleWidth = 7680U;
constexpr std::size_t kMaxInlineEncodedBytes = 6U * 1024U * 1024U;
constexpr std::size_t kMaxFileEncodedBytes = 32U * 1024U * 1024U;

struct VecPngSink {
    std::vector<std::uint8_t> *bytes{nullptr};
    std::size_t max_bytes{kMaxInlineEncodedBytes};
    bool overflow{false};
};

struct FdPngSink {
    int fd{-1};
    std::uint8_t *buf{nullptr};
    std::size_t capacity{0};
    std::size_t used{0};
    std::size_t total{0};
    std::size_t max_bytes{kMaxFileEncodedBytes};
    bool io_error{false};
    bool overflow{false};

    bool Flush() noexcept
    {
        std::size_t offset = 0;
        while (offset < used) {
            const ssize_t n = ::write(fd, buf + offset, used - offset);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                io_error = true;
                return false;
            }
            if (n == 0) {
                io_error = true;
                return false;
            }
            offset += static_cast<std::size_t>(n);
        }

        used = 0;
        return true;
    }
};

static void VecPngWriteCb(png_structp png_ptr, png_bytep data, png_size_t length)
{
    auto *sink = static_cast<VecPngSink *>(png_get_io_ptr(png_ptr));
    if (!sink || !sink->bytes || sink->overflow) {
        return;
    }

    if (sink->bytes->size() + length > sink->max_bytes) {
        sink->overflow = true;
        png_error(png_ptr, "PNG output exceeded inline size cap");
        return;
    }

    sink->bytes->insert(sink->bytes->end(), data, data + length);
}

static void FdPngWriteCb(png_structp png_ptr, png_bytep data, png_size_t length)
{
    auto *sink = static_cast<FdPngSink *>(png_get_io_ptr(png_ptr));
    if (!sink || sink->io_error || sink->overflow) {
        return;
    }

    if (sink->total + length > sink->max_bytes) {
        sink->overflow = true;
        png_error(png_ptr, "PNG output exceeded file size cap");
        return;
    }

    sink->total += length;
    std::size_t rem = length;
    const std::uint8_t *src = data;
    while (rem > 0) {
        const std::size_t room = sink->capacity - sink->used;
        if (room == 0) {
            if (!sink->Flush()) {
                png_error(png_ptr, "PNG file write failed");
                return;
            }
            continue;
        }

        const std::size_t take = std::min(rem, room);
        std::memcpy(sink->buf + sink->used, src, take);
        sink->used += take;
        src += take;
        rem -= take;
    }
}

static void NoopPngFlushCb(png_structp)
{
}

static void FdPngFlushCb(png_structp png_ptr)
{
    auto *sink = static_cast<FdPngSink *>(png_get_io_ptr(png_ptr));
    if (sink && !sink->Flush()) {
        png_error(png_ptr, "PNG file flush failed");
    }
}

static void ConvertRowNativeBgrx(const std::uint8_t *__restrict row_in, std::uint32_t width,
                                 std::uint8_t *__restrict row_out) noexcept
{
    for (std::uint32_t x = 0; x < width; ++x) {
        const std::uint8_t *px = row_in + static_cast<std::size_t>(x) * 4U;
        std::uint8_t *dst = row_out + static_cast<std::size_t>(x) * 3U;
        dst[0] = px[2];
        dst[1] = px[1];
        dst[2] = px[0];
    }
}

static void ConvertRowNativeRgbx(const std::uint8_t *__restrict row_in, std::uint32_t width,
                                 std::uint8_t *__restrict row_out) noexcept
{
    for (std::uint32_t x = 0; x < width; ++x) {
        const std::uint8_t *px = row_in + static_cast<std::size_t>(x) * 4U;
        std::uint8_t *dst = row_out + static_cast<std::size_t>(x) * 3U;
        dst[0] = px[0];
        dst[1] = px[1];
        dst[2] = px[2];
    }
}

static void BuildDownscaleLut(std::uint32_t src_w, std::uint32_t dst_w,
                              std::vector<DownscaleSpan> &lut)
{
    lut.resize(dst_w);
    for (std::uint32_t dx = 0; dx < dst_w; ++dx) {
        const std::uint32_t sx0 = (dx * src_w) / dst_w;
        const std::uint32_t sx1 = std::min(src_w, std::max(sx0 + 1U, ((dx + 1U) * src_w) / dst_w));
        lut[dx] = {sx0, sx1};
    }
}

static void ConvertRowDownscaledBgrx(const CapturedFrame &frame, std::uint32_t sy0,
                                     std::uint32_t sy1, const std::vector<DownscaleSpan> &lut,
                                     std::uint8_t *__restrict row_out) noexcept
{
    const std::uint8_t *base = frame.Data();
    const std::uint32_t row_count = sy1 - sy0;
    const std::uint32_t dst_w = static_cast<std::uint32_t>(lut.size());

    for (std::uint32_t dx = 0; dx < dst_w; ++dx) {
        const std::uint32_t sx0 = lut[dx].start;
        const std::uint32_t sx1 = lut[dx].end;
        const std::uint32_t count = row_count * (sx1 - sx0);
        const std::uint32_t inv = (65536U + (count >> 1U)) / count;

        std::uint32_t r = 0;
        std::uint32_t g = 0;
        std::uint32_t b = 0;

        for (std::uint32_t sy = sy0; sy < sy1; ++sy) {
            const std::uint32_t src_y = frame.y_invert ? (frame.height - 1U - sy) : sy;
            const std::uint8_t *row_in = base + static_cast<std::size_t>(src_y) * frame.stride;
            for (std::uint32_t sx = sx0; sx < sx1; ++sx) {
                const std::uint8_t *px = row_in + static_cast<std::size_t>(sx) * 4U;
                r += px[2];
                g += px[1];
                b += px[0];
            }
        }

        std::uint8_t *dst = row_out + static_cast<std::size_t>(dx) * 3U;
        dst[0] = static_cast<std::uint8_t>((r * inv) >> 16U);
        dst[1] = static_cast<std::uint8_t>((g * inv) >> 16U);
        dst[2] = static_cast<std::uint8_t>((b * inv) >> 16U);
    }
}

static void ConvertRowDownscaledRgbx(const CapturedFrame &frame, std::uint32_t sy0,
                                     std::uint32_t sy1, const std::vector<DownscaleSpan> &lut,
                                     std::uint8_t *__restrict row_out) noexcept
{
    const std::uint8_t *base = frame.Data();
    const std::uint32_t row_count = sy1 - sy0;
    const std::uint32_t dst_w = static_cast<std::uint32_t>(lut.size());

    for (std::uint32_t dx = 0; dx < dst_w; ++dx) {
        const std::uint32_t sx0 = lut[dx].start;
        const std::uint32_t sx1 = lut[dx].end;
        const std::uint32_t count = row_count * (sx1 - sx0);
        const std::uint32_t inv = (65536U + (count >> 1U)) / count;

        std::uint32_t r = 0;
        std::uint32_t g = 0;
        std::uint32_t b = 0;

        for (std::uint32_t sy = sy0; sy < sy1; ++sy) {
            const std::uint32_t src_y = frame.y_invert ? (frame.height - 1U - sy) : sy;
            const std::uint8_t *row_in = base + static_cast<std::size_t>(src_y) * frame.stride;
            for (std::uint32_t sx = sx0; sx < sx1; ++sx) {
                const std::uint8_t *px = row_in + static_cast<std::size_t>(sx) * 4U;
                r += px[0];
                g += px[1];
                b += px[2];
            }
        }

        std::uint8_t *dst = row_out + static_cast<std::size_t>(dx) * 3U;
        dst[0] = static_cast<std::uint8_t>((r * inv) >> 16U);
        dst[1] = static_cast<std::uint8_t>((g * inv) >> 16U);
        dst[2] = static_cast<std::uint8_t>((b * inv) >> 16U);
    }
}

static void WritePngRows(png_structp png_ptr, const CapturedFrame &frame, std::uint32_t out_w,
                         std::uint32_t out_h, EncodeScratch &scratch)
{
    const bool native = (out_w == frame.width && out_h == frame.height);
    const bool is_bgrx = (frame.pixel_order == PixelOrder::Bgrx);

    for (std::uint32_t dy = 0; dy < out_h; ++dy) {
        if (native) {
            const std::uint32_t src_y = frame.y_invert ? (frame.height - 1U - dy) : dy;
            const std::uint8_t *row_in =
                frame.Data() + static_cast<std::size_t>(src_y) * frame.stride;
            if (is_bgrx) {
                ConvertRowNativeBgrx(row_in, frame.width, scratch.row_rgb.data());
            } else {
                ConvertRowNativeRgbx(row_in, frame.width, scratch.row_rgb.data());
            }
        } else {
            const std::uint32_t sy0 = (dy * frame.height) / out_h;
            const std::uint32_t sy1 =
                std::min(frame.height, std::max(sy0 + 1U, ((dy + 1U) * frame.height) / out_h));
            if (is_bgrx) {
                ConvertRowDownscaledBgrx(frame, sy0, sy1, scratch.sx_lut, scratch.row_rgb.data());
            } else {
                ConvertRowDownscaledRgbx(frame, sy0, sy1, scratch.sx_lut, scratch.row_rgb.data());
            }
        }

        png_write_row(png_ptr, scratch.row_rgb.data());
    }
}

static bool EncodePngToBuffer(const CapturedFrame &frame, std::uint32_t out_w, std::uint32_t out_h,
                              CaptureFormat fmt, EncodeScratch &scratch, std::string *diagnostic)
{
    png_structp png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png_ptr) {
        if (diagnostic) {
            *diagnostic = "png_create_write_struct failed";
        }
        return false;
    }

    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_write_struct(&png_ptr, nullptr);
        if (diagnostic) {
            *diagnostic = "png_create_info_struct failed";
        }
        return false;
    }

    scratch.encoded_buf.clear();
    scratch.row_rgb.resize(static_cast<std::size_t>(out_w) * 3U);
    if (out_w != frame.width || out_h != frame.height) {
        BuildDownscaleLut(frame.width, out_w, scratch.sx_lut);
    }

    VecPngSink sink{&scratch.encoded_buf, kMaxInlineEncodedBytes, false};

    if (setjmp(png_jmpbuf(png_ptr)) != 0) {
        png_destroy_write_struct(&png_ptr, &info_ptr);
        if (diagnostic) {
            *diagnostic = sink.overflow ? "Encoded PNG exceeded 6 MiB inline cap"
                                        : "libpng buffer encoding failed";
        }
        return false;
    }

    const bool fast_mode = (fmt == CaptureFormat::PngFast);
    png_set_write_fn(png_ptr, &sink, VecPngWriteCb, NoopPngFlushCb);
    png_set_compression_level(png_ptr, fast_mode ? 0 : 1);
    png_set_compression_buffer_size(png_ptr, 65536U);
    png_set_filter(png_ptr, 0, fast_mode ? PNG_FILTER_NONE : PNG_FILTER_SUB);
    png_set_IHDR(png_ptr, info_ptr, out_w, out_h, 8, PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png_ptr, info_ptr);
    WritePngRows(png_ptr, frame, out_w, out_h, scratch);
    png_write_end(png_ptr, nullptr);
    png_destroy_write_struct(&png_ptr, &info_ptr);
    return true;
}

static bool EncodePngDirectToFd(const CapturedFrame &frame, std::uint32_t out_w,
                                std::uint32_t out_h, CaptureFormat fmt, int fd,
                                EncodeScratch &scratch, std::size_t &out_bytes,
                                std::string *diagnostic)
{
    png_structp png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png_ptr) {
        if (diagnostic) {
            *diagnostic = "png_create_write_struct failed";
        }
        return false;
    }

    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_write_struct(&png_ptr, nullptr);
        if (diagnostic) {
            *diagnostic = "png_create_info_struct failed";
        }
        return false;
    }

    scratch.row_rgb.resize(static_cast<std::size_t>(out_w) * 3U);
    if (out_w != frame.width || out_h != frame.height) {
        BuildDownscaleLut(frame.width, out_w, scratch.sx_lut);
    }

    FdPngSink sink;
    sink.fd = fd;
    sink.buf = scratch.file_buf.data();
    sink.capacity = scratch.file_buf.size();

    if (setjmp(png_jmpbuf(png_ptr)) != 0) {
        png_destroy_write_struct(&png_ptr, &info_ptr);
        if (diagnostic) {
            *diagnostic = sink.overflow ? "Encoded PNG exceeded file size cap"
                                        : "Direct-FD libpng write failed";
        }
        return false;
    }

    const bool fast_mode = (fmt == CaptureFormat::PngFast);
    png_set_write_fn(png_ptr, &sink, FdPngWriteCb, FdPngFlushCb);
    png_set_compression_level(png_ptr, fast_mode ? 0 : 1);
    png_set_compression_buffer_size(png_ptr, 65536U);
    png_set_filter(png_ptr, 0, fast_mode ? PNG_FILTER_NONE : PNG_FILTER_SUB);
    png_set_IHDR(png_ptr, info_ptr, out_w, out_h, 8, PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png_ptr, info_ptr);
    WritePngRows(png_ptr, frame, out_w, out_h, scratch);
    png_write_end(png_ptr, nullptr);
    png_destroy_write_struct(&png_ptr, &info_ptr);

    if (!sink.Flush()) {
        if (diagnostic) {
            *diagnostic = "Failed flushing final PNG bytes to file";
        }
        return false;
    }

    out_bytes = sink.total;
    return true;
}

static bool WriteAllFd(int fd, const std::uint8_t *data, std::size_t size) noexcept
{
    std::size_t offset = 0;
    while (offset < size) {
        const ssize_t n = ::write(fd, data + offset, size - offset);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        offset += static_cast<std::size_t>(n);
    }

    return true;
}

static std::string EncodeBase64(const std::vector<std::uint8_t> &bytes)
{
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    std::string out;
    out.reserve(((bytes.size() + 2U) / 3U) * 4U);

    std::size_t i = 0;
    while (i + 2U < bytes.size()) {
        const std::uint32_t triple = (static_cast<std::uint32_t>(bytes[i]) << 16U) |
                                     (static_cast<std::uint32_t>(bytes[i + 1U]) << 8U) |
                                     static_cast<std::uint32_t>(bytes[i + 2U]);
        out.push_back(kTable[(triple >> 18U) & 0x3FU]);
        out.push_back(kTable[(triple >> 12U) & 0x3FU]);
        out.push_back(kTable[(triple >> 6U) & 0x3FU]);
        out.push_back(kTable[triple & 0x3FU]);
        i += 3U;
    }

    const std::size_t rem = bytes.size() - i;
    if (rem == 1U) {
        const std::uint32_t v = static_cast<std::uint32_t>(bytes[i]) << 16U;
        out.push_back(kTable[(v >> 18U) & 0x3FU]);
        out.push_back(kTable[(v >> 12U) & 0x3FU]);
        out.push_back('=');
        out.push_back('=');
    } else if (rem == 2U) {
        const std::uint32_t v = (static_cast<std::uint32_t>(bytes[i]) << 16U) |
                                (static_cast<std::uint32_t>(bytes[i + 1U]) << 8U);
        out.push_back(kTable[(v >> 18U) & 0x3FU]);
        out.push_back(kTable[(v >> 12U) & 0x3FU]);
        out.push_back(kTable[(v >> 6U) & 0x3FU]);
        out.push_back('=');
    }

    return out;
}

static bool PrepareOutputFilePaths(const std::filesystem::path &dir, std::string_view extension,
                                   std::filesystem::path &tmp_path,
                                   std::filesystem::path &final_path, int &out_fd,
                                   std::string *diagnostic)
{
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        if (diagnostic) {
            *diagnostic = "Failed to create screenshot directory '" + dir.string() + "'";
        }
        return false;
    }
    ::chmod(dir.c_str(), 0700);

    static std::atomic<std::uint64_t> seq{0};
    const std::uint64_t id = ++seq;
    const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();

    std::ostringstream name_buf;
    name_buf << PRISM_CAPTURE_FILE_PREFIX << std::setw(13) << std::setfill('0') << now_ms << "-"
             << std::setw(5) << std::setfill('0') << id << extension;
    final_path = dir / name_buf.str();
    tmp_path = dir / ("." + name_buf.str() + ".tmp." + std::to_string(::getpid()));

    out_fd = ::open(tmp_path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, S_IRUSR | S_IWUSR);
    if (out_fd < 0) {
        if (diagnostic) {
            *diagnostic =
                "Failed to open temporary screenshot file: " + std::string(std::strerror(errno));
        }
        return false;
    }

    return true;
}

static void PruneOldCaptures(const EncodePolicy &policy)
{
    if (policy.max_retained_files == 0) {
        return;
    }

    std::unique_lock<std::mutex> lock;
    if (policy.prune_mutex) {
        lock = std::unique_lock<std::mutex>(*policy.prune_mutex);
    }

    std::error_code ec;
    std::vector<std::filesystem::path> files;
    for (const auto &entry : std::filesystem::directory_iterator(policy.output_dir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const std::string name = entry.path().filename().string();
        if (name.starts_with(PRISM_CAPTURE_FILE_PREFIX) &&
            (name.ends_with(PRISM_CAPTURE_EXT_PNG) || name.ends_with(PRISM_CAPTURE_EXT_JPEG))) {
            files.push_back(entry.path());
        }
    }

    if (files.size() <= policy.max_retained_files) {
        return;
    }

    std::sort(files.begin(), files.end());
    const std::size_t to_remove = files.size() - policy.max_retained_files;
    for (std::size_t i = 0; i < to_remove; ++i) {
        std::filesystem::remove(files[i], ec);
    }
}

#ifdef PRISM_CAPTURE_HAS_TURBOJPEG
static bool EncodeJpegToBuffer(const CapturedFrame &frame, std::uint32_t out_w, std::uint32_t out_h,
                               std::uint32_t quality, EncodeScratch &scratch,
                               std::string *diagnostic)
{
    tjhandle handle = tjInitCompress();
    if (!handle) {
        if (diagnostic) {
            *diagnostic = "tjInitCompress failed";
        }
        return false;
    }

    const int q = static_cast<int>(std::clamp<std::uint32_t>(quality, 30U, 98U));
    const int flags = frame.y_invert ? (TJFLAG_BOTTOMUP | TJFLAG_FASTDCT) : TJFLAG_FASTDCT;
    unsigned char *jpeg_buf = nullptr;
    unsigned long jpeg_size = 0;
    int rc = -1;

    if (out_w == frame.width && out_h == frame.height) {
        const int pix_fmt = (frame.pixel_order == PixelOrder::Bgrx) ? TJPF_BGRX : TJPF_RGBX;
        rc = tjCompress2(handle, frame.Data(), static_cast<int>(frame.width),
                         static_cast<int>(frame.stride), static_cast<int>(frame.height), pix_fmt,
                         &jpeg_buf, &jpeg_size, TJSAMP_420, q, flags);
    } else {
        std::vector<std::uint8_t> rgb(static_cast<std::size_t>(out_w) * out_h * 3U);
        BuildDownscaleLut(frame.width, out_w, scratch.sx_lut);
        const bool is_bgrx = (frame.pixel_order == PixelOrder::Bgrx);
        for (std::uint32_t dy = 0; dy < out_h; ++dy) {
            const std::uint32_t sy0 = (dy * frame.height) / out_h;
            const std::uint32_t sy1 =
                std::min(frame.height, std::max(sy0 + 1U, ((dy + 1U) * frame.height) / out_h));
            std::uint8_t *dst_row = rgb.data() + static_cast<std::size_t>(dy) * out_w * 3U;
            if (is_bgrx) {
                ConvertRowDownscaledBgrx(frame, sy0, sy1, scratch.sx_lut, dst_row);
            } else {
                ConvertRowDownscaledRgbx(frame, sy0, sy1, scratch.sx_lut, dst_row);
            }
        }
        rc = tjCompress2(handle, rgb.data(), static_cast<int>(out_w), 0, static_cast<int>(out_h),
                         TJPF_RGB, &jpeg_buf, &jpeg_size, TJSAMP_420, q, TJFLAG_FASTDCT);
    }

    tjDestroy(handle);
    if (rc != 0 || !jpeg_buf || jpeg_size == 0) {
        if (jpeg_buf) {
            tjFree(jpeg_buf);
        }
        if (diagnostic) {
            *diagnostic = "libturbojpeg compression failed";
        }
        return false;
    }

    scratch.encoded_buf.assign(jpeg_buf, jpeg_buf + jpeg_size);
    tjFree(jpeg_buf);
    return true;
}
#endif

} // namespace

bool IsJpegEncoderAvailable() noexcept
{
#ifdef PRISM_CAPTURE_HAS_TURBOJPEG
    return true;
#else
    return false;
#endif
}

CaptureFormat ResolveEffectiveFormat(CaptureFormat requested, CaptureDelivery delivery,
                                     CaptureFormat default_file_format) noexcept
{
    if (requested != CaptureFormat::Auto) {
        return requested;
    }

    if (delivery == CaptureDelivery::File) {
        if (default_file_format == CaptureFormat::Jpeg && !IsJpegEncoderAvailable()) {
            return CaptureFormat::PngFast;
        }
        return (default_file_format == CaptureFormat::Auto) ? CaptureFormat::PngFast
                                                            : default_file_format;
    }

    return IsJpegEncoderAvailable() ? CaptureFormat::Jpeg : CaptureFormat::Png;
}

bool EncodeAndDeliverFrame(const CapturedFrame &frame, const CaptureRequestDto &request,
                           CaptureDelivery delivery, CaptureFormat effective_format,
                           const EncodePolicy &policy, EncodeScratch &scratch,
                           CaptureReplyDto &reply, std::string *diagnostic)
{
    if (!frame.Data() || frame.width == 0 || frame.height == 0) {
        if (diagnostic) {
            *diagnostic = "Captured frame has empty pixel buffer";
        }
        return false;
    }

    if (effective_format == CaptureFormat::Jpeg && !IsJpegEncoderAvailable()) {
        if (diagnostic) {
            *diagnostic =
                "JPEG format requested, but prism-captured was built without libturbojpeg";
        }
        return false;
    }

    const auto encode_start = CaptureClock::now();

    std::uint32_t out_w = frame.width;
    std::uint32_t out_h = frame.height;
    if (request.max_width > 0U && request.max_width < frame.width) {
        out_w = std::clamp(request.max_width, kMinDownscaleWidth, kMaxDownscaleWidth);
        const std::uint64_t scaled_h =
            (static_cast<std::uint64_t>(frame.height) * out_w + frame.width / 2U) / frame.width;
        out_h = static_cast<std::uint32_t>(std::max<std::uint64_t>(1U, scaled_h));
    }

    std::size_t encoded_bytes = 0;
    std::string saved_path;
    std::string base64_data;

    if (delivery == CaptureDelivery::File && effective_format != CaptureFormat::Jpeg) {
        std::filesystem::path tmp_path;
        std::filesystem::path final_path;
        int fd = -1;
        if (!PrepareOutputFilePaths(policy.output_dir, CaptureFileExtension(effective_format),
                                    tmp_path, final_path, fd, diagnostic)) {
            return false;
        }

        const bool encoded = EncodePngDirectToFd(frame, out_w, out_h, effective_format, fd, scratch,
                                                 encoded_bytes, diagnostic);
        const int close_rc = ::close(fd);
        if (!encoded || close_rc != 0) {
            ::unlink(tmp_path.c_str());
            if (diagnostic && diagnostic->empty()) {
                *diagnostic = "Failed finalizing direct-FD PNG screenshot file";
            }
            return false;
        }

        if (::rename(tmp_path.c_str(), final_path.c_str()) != 0) {
            ::unlink(tmp_path.c_str());
            if (diagnostic) {
                *diagnostic = "Failed to atomically commit screenshot file: " +
                              std::string(std::strerror(errno));
            }
            return false;
        }

        PruneOldCaptures(policy);
        saved_path = final_path.string();
    } else {
        bool encoded = false;
        if (effective_format == CaptureFormat::Jpeg) {
#ifdef PRISM_CAPTURE_HAS_TURBOJPEG
            encoded =
                EncodeJpegToBuffer(frame, out_w, out_h, request.jpeg_quality, scratch, diagnostic);
#endif
        } else {
            encoded = EncodePngToBuffer(frame, out_w, out_h, effective_format, scratch, diagnostic);
        }

        if (!encoded) {
            return false;
        }

        encoded_bytes = scratch.encoded_buf.size();

        if (delivery == CaptureDelivery::File || delivery == CaptureDelivery::Both) {
            std::filesystem::path tmp_path;
            std::filesystem::path final_path;
            int fd = -1;
            if (!PrepareOutputFilePaths(policy.output_dir, CaptureFileExtension(effective_format),
                                        tmp_path, final_path, fd, diagnostic)) {
                return false;
            }

            const bool wrote =
                WriteAllFd(fd, scratch.encoded_buf.data(), scratch.encoded_buf.size());
            const int close_rc = ::close(fd);
            if (!wrote || close_rc != 0 || ::rename(tmp_path.c_str(), final_path.c_str()) != 0) {
                ::unlink(tmp_path.c_str());
                if (diagnostic) {
                    *diagnostic = "Failed to save encoded screenshot file";
                }
                return false;
            }

            PruneOldCaptures(policy);
            saved_path = final_path.string();
        }

        if (delivery == CaptureDelivery::Inline || delivery == CaptureDelivery::Both) {
            base64_data = EncodeBase64(scratch.encoded_buf);
        }
    }

    reply.ok = true;
    reply.output_name = frame.output_name;
    reply.delivery = std::string(CaptureDeliveryName(delivery));
    reply.format = std::string(CaptureFormatName(effective_format));
    reply.mime_type = std::string(CaptureMimeType(effective_format));
    reply.file_path = std::move(saved_path);
    reply.data_base64 = std::move(base64_data);
    reply.width = out_w;
    reply.height = out_h;
    reply.native_width = frame.width;
    reply.native_height = frame.height;
    reply.encoded_bytes = encoded_bytes;
    reply.encode_ms = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(CaptureClock::now() - encode_start)
            .count());
    reply.jpeg_available = IsJpegEncoderAvailable();
    reply.retained_limit = policy.max_retained_files;
    return true;
}

} // namespace prism::capture
