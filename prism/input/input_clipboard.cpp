#include "input_wayland_p.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

namespace prism::input {

namespace {

constexpr std::size_t kMaxClipboardBytes = 1024U * 1024U; // 1 MiB safety cap
constexpr std::size_t kMaxPendingOffers = 32U;
constexpr std::size_t kMaxConcurrentSends = 8U;
constexpr std::uint64_t kClipboardSendDeadlineNs = 1500000000ULL;
constexpr int kClipboardRoundtripTimeoutMs = 800;
constexpr std::string_view kMimeTextUtf8 = "text/plain;charset=utf-8";
constexpr std::string_view kMimeTextPlain = "text/plain";
constexpr std::string_view kMimeUtf8String = "UTF8_STRING";

std::uint64_t MonotonicNs() noexcept
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(InputClock::now().time_since_epoch())
            .count());
}

void OfferMimeCb(void *data, zwlr_data_control_offer_v1 *, const char *mime_type)
{
    auto *offer = static_cast<PendingDataOffer *>(data);
    if (offer && mime_type && offer->mime_types.size() < 64U) {
        offer->mime_types.emplace_back(mime_type);
    }
}

const zwlr_data_control_offer_v1_listener kOfferListener = {
    OfferMimeCb,
};

void DeviceDataOfferCb(void *data, zwlr_data_control_device_v1 *, zwlr_data_control_offer_v1 *offer)
{
    static_cast<WaylandInputDriver *>(data)->OnDataOffer(offer);
}

void DeviceSelectionCb(void *data, zwlr_data_control_device_v1 *, zwlr_data_control_offer_v1 *offer)
{
    static_cast<WaylandInputDriver *>(data)->OnSelection(offer);
}

void DeviceFinishedCb(void *data, zwlr_data_control_device_v1 *)
{
    static_cast<WaylandInputDriver *>(data)->OnDataDeviceFinished();
}

void DevicePrimarySelectionCb(void *data, zwlr_data_control_device_v1 *,
                              zwlr_data_control_offer_v1 *offer)
{
    static_cast<WaylandInputDriver *>(data)->OnPrimarySelection(offer);
}

const zwlr_data_control_device_v1_listener kDataDeviceListener = {
    DeviceDataOfferCb,
    DeviceSelectionCb,
    DeviceFinishedCb,
    DevicePrimarySelectionCb,
};

void SourceSendCb(void *data, zwlr_data_control_source_v1 *source, const char *mime_type, int fd)
{
    static_cast<WaylandInputDriver *>(data)->OnSourceSend(source, mime_type, fd);
}

void SourceCancelledCb(void *data, zwlr_data_control_source_v1 *source)
{
    static_cast<WaylandInputDriver *>(data)->OnSourceCancelled(source);
}

const zwlr_data_control_source_v1_listener kSourceListener = {
    SourceSendCb,
    SourceCancelledCb,
};

bool HasMime(const std::vector<std::string> &mimes, std::string_view target) noexcept
{
    for (const auto &m : mimes) {
        if (m == target) {
            return true;
        }
    }
    return false;
}

bool TryWriteNonBlockingStep(int fd, const std::string &payload, std::size_t &offset,
                             bool &out_finished) noexcept
{
    out_finished = false;
    while (offset < payload.size()) {
        const ssize_t n = ::write(fd, payload.data() + offset, payload.size() - offset);
        if (n > 0) {
            offset += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return true; // Still in progress; continue on next POLLOUT.
        }
        return false; // Broken pipe or fatal error.
    }

    out_finished = true;
    return true;
}

} // namespace

void WaylandInputDriver::AttachDataDevice() noexcept
{
    if (!data_ctrl_mgr_ || !seat_) {
        return;
    }
    data_dev_ = zwlr_data_control_manager_v1_get_data_device(data_ctrl_mgr_, seat_);
    if (data_dev_) {
        zwlr_data_control_device_v1_add_listener(data_dev_, &kDataDeviceListener, this);
    }
}

void WaylandInputDriver::ClearSelectionOffer() noexcept
{
    if (selection_offer_) {
        if (selection_offer_->proxy) {
            zwlr_data_control_offer_v1_destroy(selection_offer_->proxy);
        }
        selection_offer_.reset();
    }
}

void WaylandInputDriver::ClearOwnSource() noexcept
{
    if (own_source_) {
        zwlr_data_control_source_v1_destroy(own_source_);
        own_source_ = nullptr;
    }
    own_clipboard_payload_.reset();
    own_clipboard_mime_.clear();
}

void WaylandInputDriver::ClearActiveSends() noexcept
{
    for (auto &send : active_sends_) {
        if (send.fd >= 0) {
            ::close(send.fd);
            send.fd = -1;
        }
    }
    active_sends_.clear();
}

void WaylandInputDriver::OnDataOffer(zwlr_data_control_offer_v1 *offer)
{
    if (!offer) {
        return;
    }

    while (pending_offers_.size() >= kMaxPendingOffers) {
        if (pending_offers_.front() && pending_offers_.front()->proxy) {
            zwlr_data_control_offer_v1_destroy(pending_offers_.front()->proxy);
        }
        pending_offers_.erase(pending_offers_.begin());
    }

    auto entry = std::make_unique<PendingDataOffer>();
    entry->proxy = offer;
    zwlr_data_control_offer_v1_add_listener(offer, &kOfferListener, entry.get());
    pending_offers_.push_back(std::move(entry));
}

void WaylandInputDriver::OnSelection(zwlr_data_control_offer_v1 *offer)
{
    ClearSelectionOffer();
    if (!offer) {
        return;
    }

    for (auto it = pending_offers_.begin(); it != pending_offers_.end(); ++it) {
        if (*it && (*it)->proxy == offer) {
            selection_offer_ = std::move(*it);
            pending_offers_.erase(it);
            return;
        }
    }

    auto fallback = std::make_unique<PendingDataOffer>();
    fallback->proxy = offer;
    selection_offer_ = std::move(fallback);
}

void WaylandInputDriver::OnPrimarySelection(zwlr_data_control_offer_v1 *offer)
{
    if (!offer) {
        return;
    }

    // We do not hold primary selection; destroy the offer immediately to prevent leaks.
    for (auto it = pending_offers_.begin(); it != pending_offers_.end(); ++it) {
        if (*it && (*it)->proxy == offer) {
            pending_offers_.erase(it);
            break;
        }
    }
    zwlr_data_control_offer_v1_destroy(offer);
}

void WaylandInputDriver::OnDataDeviceFinished()
{
    ClearSelectionOffer();
    ClearOwnSource();
    if (data_dev_) {
        zwlr_data_control_device_v1_destroy(data_dev_);
        data_dev_ = nullptr;
    }
}

void WaylandInputDriver::OnSourceSend(zwlr_data_control_source_v1 *source, const char *, int fd)
{
    if (fd < 0) {
        return;
    }

    if (source != own_source_ || !own_clipboard_payload_) {
        ::close(fd);
        return;
    }

    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    std::size_t offset = 0;
    bool finished = false;
    const bool ok = TryWriteNonBlockingStep(fd, *own_clipboard_payload_, offset, finished);
    if (!ok || finished) {
        ::close(fd);
        return;
    }

    // Payload exceeded kernel pipe buffer (e.g. > 64 KiB): finish asynchronously via main poll().
    if (active_sends_.size() >= kMaxConcurrentSends) {
        ::close(fd);
        return;
    }

    active_sends_.push_back(
        {fd, own_clipboard_payload_, offset, MonotonicNs() + kClipboardSendDeadlineNs});
}

void WaylandInputDriver::PumpActiveSends(std::uint64_t now_ns) noexcept
{
    std::size_t idx = 0;
    while (idx < active_sends_.size()) {
        auto &item = active_sends_[idx];
        bool remove = false;
        if (!item.payload || now_ns >= item.deadline_ns) {
            remove = true;
        } else {
            bool finished = false;
            const bool ok = TryWriteNonBlockingStep(item.fd, *item.payload, item.offset, finished);
            if (!ok || finished) {
                remove = true;
            }
        }

        if (remove) {
            if (item.fd >= 0) {
                ::close(item.fd);
            }
            active_sends_.erase(active_sends_.begin() + static_cast<std::ptrdiff_t>(idx));
        } else {
            ++idx;
        }
    }
}

void WaylandInputDriver::OnSourceCancelled(zwlr_data_control_source_v1 *source)
{
    if (source == own_source_) {
        ClearOwnSource();
    } else if (source) {
        zwlr_data_control_source_v1_destroy(source);
    }
}

ClipboardReadStart WaylandInputDriver::BeginReadClipboard(std::string_view preferred_mime)
{
    ClipboardReadStart out;
    std::string diag;
    if (!EnsureConnected(kClipboardRoundtripTimeoutMs, &diag)) {
        out.error = std::move(diag);
        return out;
    }
    if (!data_dev_) {
        out.error = "Compositor does not expose zwlr_data_control_manager_v1";
        return out;
    }

    const auto deadline =
        InputClock::now() + std::chrono::milliseconds(kClipboardRoundtripTimeoutMs);
    if (!RoundtripBounded(deadline, &diag)) {
        Disconnect();
        out.error = std::move(diag);
        return out;
    }

    // Self-owned clipboard: serve directly in O(1) without self-deadlocking on a pipe.
    if (own_source_ && own_clipboard_payload_) {
        out.ok = true;
        out.immediate = true;
        out.has_selection = true;
        out.mime_type = own_clipboard_mime_;
        out.text = *own_clipboard_payload_;
        return out;
    }

    if (!selection_offer_ || !selection_offer_->proxy) {
        out.ok = true;
        out.immediate = true;
        out.has_selection = false;
        return out;
    }

    std::string chosen;
    if (!preferred_mime.empty() && HasMime(selection_offer_->mime_types, preferred_mime)) {
        chosen = std::string(preferred_mime);
    } else if (HasMime(selection_offer_->mime_types, kMimeTextUtf8)) {
        chosen = std::string(kMimeTextUtf8);
    } else if (HasMime(selection_offer_->mime_types, kMimeTextPlain)) {
        chosen = std::string(kMimeTextPlain);
    } else if (HasMime(selection_offer_->mime_types, kMimeUtf8String)) {
        chosen = std::string(kMimeUtf8String);
    } else {
        out.error = "Current clipboard selection does not offer a UTF-8 text MIME type";
        return out;
    }

    int pipe_fds[2]{-1, -1};
    if (::pipe2(pipe_fds, O_NONBLOCK | O_CLOEXEC) != 0) {
        out.error = "pipe2 failed while reading clipboard";
        return out;
    }

    zwlr_data_control_offer_v1_receive(selection_offer_->proxy, chosen.c_str(), pipe_fds[1]);
    ::close(pipe_fds[1]);
    if (!FlushDisplayBounded(deadline, &diag)) {
        ::close(pipe_fds[0]);
        Disconnect();
        out.error = std::move(diag);
        return out;
    }

    out.ok = true;
    out.immediate = false;
    out.has_selection = true;
    out.pipe_read_fd = pipe_fds[0];
    out.mime_type = std::move(chosen);
    return out;
}

bool WaylandInputDriver::WriteClipboard(std::string_view text, std::string_view mime_type,
                                        std::string *diagnostic)
{
    if (text.size() > kMaxClipboardBytes) {
        if (diagnostic) {
            *diagnostic = "Clipboard payload exceeds 1 MiB safety limit";
        }
        return false;
    }

    if (!EnsureConnected(kClipboardRoundtripTimeoutMs, diagnostic)) {
        return false;
    }
    if (!data_ctrl_mgr_ || !data_dev_) {
        if (diagnostic) {
            *diagnostic = "Compositor does not expose zwlr_data_control_manager_v1";
        }
        return false;
    }

    ClearOwnSource();

    zwlr_data_control_source_v1 *source =
        zwlr_data_control_manager_v1_create_data_source(data_ctrl_mgr_);
    if (!source) {
        if (diagnostic) {
            *diagnostic = "zwlr_data_control_manager_v1_create_data_source failed";
        }
        return false;
    }

    const std::string effective_mime =
        mime_type.empty() ? std::string(kMimeTextUtf8) : std::string(mime_type);
    zwlr_data_control_source_v1_add_listener(source, &kSourceListener, this);
    zwlr_data_control_source_v1_offer(source, effective_mime.c_str());
    if (effective_mime != kMimeTextUtf8) {
        zwlr_data_control_source_v1_offer(source, std::string(kMimeTextUtf8).c_str());
    }
    if (effective_mime != kMimeTextPlain) {
        zwlr_data_control_source_v1_offer(source, std::string(kMimeTextPlain).c_str());
    }
    if (effective_mime != kMimeUtf8String) {
        zwlr_data_control_source_v1_offer(source, std::string(kMimeUtf8String).c_str());
    }

    own_source_ = source;
    own_clipboard_payload_ = std::make_shared<const std::string>(text);
    own_clipboard_mime_ = effective_mime;
    zwlr_data_control_device_v1_set_selection(data_dev_, source);

    const auto deadline =
        InputClock::now() + std::chrono::milliseconds(kClipboardRoundtripTimeoutMs);
    if (!RoundtripBounded(deadline, diagnostic)) {
        Disconnect();
        return false;
    }
    return true;
}

} // namespace prism::input
