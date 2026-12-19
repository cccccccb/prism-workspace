#pragma once

#include "capture_wayland_p.hpp"

#include "prism/capture/capture_contract.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace prism::capture {

struct DownscaleSpan {
    std::uint32_t start{0};
    std::uint32_t end{0};
};

struct EncodeScratch {
    std::vector<std::uint8_t> row_rgb;
    std::vector<DownscaleSpan> sx_lut;
    std::vector<std::uint8_t> encoded_buf;
    std::array<std::uint8_t, 65536> file_buf{};
};

struct EncodePolicy {
    std::filesystem::path output_dir;
    CaptureFormat default_file_format{CaptureFormat::PngFast};
    std::size_t max_retained_files{8U};
    std::mutex *prune_mutex{nullptr};
};

bool IsJpegEncoderAvailable() noexcept;

CaptureFormat ResolveEffectiveFormat(CaptureFormat requested, CaptureDelivery delivery,
                                     CaptureFormat default_file_format) noexcept;

bool EncodeAndDeliverFrame(const CapturedFrame &frame, const CaptureRequestDto &request,
                           CaptureDelivery delivery, CaptureFormat effective_format,
                           const EncodePolicy &policy, EncodeScratch &scratch,
                           CaptureReplyDto &reply, std::string *diagnostic);

} // namespace prism::capture
