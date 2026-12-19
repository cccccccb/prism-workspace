#include "capture_wayland_p.hpp"

#include <cerrno>
#include <cstring>
#include <unistd.h>

namespace prism::capture {

namespace {

constexpr std::uint32_t kMaxCaptureWidth = 7680U;
constexpr std::uint32_t kMaxCaptureHeight = 4320U;
constexpr std::size_t kMaxShmBytes = 64U * 1024U * 1024U;

} // namespace

ShmMapping::~ShmMapping()
{
    Release();
}

void ShmMapping::Release() noexcept
{
    if (mapped != MAP_FAILED && size > 0) {
        ::munmap(mapped, size);
        mapped = MAP_FAILED;
    }
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
    size = 0;
}

bool ShmMapping::Allocate(std::size_t bytes, std::string *diagnostic)
{
    Release();
    if (bytes == 0 || bytes > kMaxShmBytes) {
        if (diagnostic) {
            *diagnostic = "SHM buffer exceeds 64 MiB safety cap";
        }
        return false;
    }

    fd = ::memfd_create("prism-captured-shm", MFD_CLOEXEC);
    if (fd < 0) {
        if (diagnostic) {
            *diagnostic = "memfd_create failed: " + std::string(std::strerror(errno));
        }
        return false;
    }

    if (::ftruncate(fd, static_cast<off_t>(bytes)) < 0) {
        Release();
        if (diagnostic) {
            *diagnostic = "ftruncate failed on SHM capture buffer";
        }
        return false;
    }

    mapped = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mapped == MAP_FAILED) {
        Release();
        if (diagnostic) {
            *diagnostic = "mmap failed on SHM capture buffer";
        }
        return false;
    }

    size = bytes;
    return true;
}

FrameSlot::~FrameSlot()
{
    ResetAll();
}

void FrameSlot::ReleaseWayland() noexcept
{
    if (buffer) {
        wl_buffer_destroy(buffer);
        buffer = nullptr;
    }
    if (pool) {
        wl_shm_pool_destroy(pool);
        pool = nullptr;
    }
    width = 0;
    height = 0;
    stride = 0;
    format = 0;
}

void FrameSlot::ResetAll() noexcept
{
    ReleaseWayland();
    mapping.reset();
}

bool FrameSlot::IsBusy() const noexcept
{
    return mapping && mapping.use_count() > 1;
}

bool FrameSlot::Ensure(wl_shm *shm, std::uint32_t w, std::uint32_t h, std::uint32_t s,
                       std::uint32_t fmt, std::string *diagnostic)
{
    if (buffer && mapping && width == w && height == h && stride == s && format == fmt) {
        return true;
    }

    ReleaseWayland();
    if (!shm || w == 0 || h == 0 || w > kMaxCaptureWidth || h > kMaxCaptureHeight || s < w * 4U) {
        if (diagnostic) {
            *diagnostic = "Invalid screencopy buffer geometry";
        }
        return false;
    }

    const std::size_t total = static_cast<std::size_t>(s) * h;
    if (!mapping || mapping->size != total) {
        auto next_map = std::make_shared<ShmMapping>();
        if (!next_map->Allocate(total, diagnostic)) {
            return false;
        }
        mapping = std::move(next_map);
    }

    pool = wl_shm_create_pool(shm, mapping->fd, static_cast<std::int32_t>(total));
    if (!pool) {
        ReleaseWayland();
        if (diagnostic) {
            *diagnostic = "wl_shm_create_pool failed";
        }
        return false;
    }

    buffer =
        wl_shm_pool_create_buffer(pool, 0, static_cast<std::int32_t>(w),
                                  static_cast<std::int32_t>(h), static_cast<std::int32_t>(s), fmt);
    if (!buffer) {
        ReleaseWayland();
        if (diagnostic) {
            *diagnostic = "wl_shm_pool_create_buffer failed";
        }
        return false;
    }

    width = w;
    height = h;
    stride = s;
    format = fmt;
    return true;
}

} // namespace prism::capture
