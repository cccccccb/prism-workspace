#pragma once

#include "virtual-keyboard-unstable-v1-client-protocol.h"
#include "wlr-data-control-unstable-v1-client-protocol.h"
#include "wlr-virtual-pointer-unstable-v1-client-protocol.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

namespace prism::input {

using InputClock = std::chrono::steady_clock;

enum class PointerOp : std::uint8_t {
    Move,
    Click,
    DoubleClick,
    Down,
    Up,
    Scroll,
};

enum class PointerButton : std::uint8_t {
    Left,
    Right,
    Middle,
};

enum class KeyboardOp : std::uint8_t {
    TypeText,
    Key,
    Shortcut,
};

struct InputStatusInfo {
    bool connected{false};
    bool has_keyboard{false};
    bool has_pointer{false};
    bool has_clipboard{false};
    bool clipboard_owned{false};
    std::uint32_t output_width{0};
    std::uint32_t output_height{0};
};

struct ClipboardReadStart {
    bool ok{false};
    bool immediate{false};
    bool has_selection{false};
    int pipe_read_fd{-1};
    std::string mime_type;
    std::string text;
    std::string error;
};

struct ActiveClipboardSend {
    int fd{-1};
    std::shared_ptr<const std::string> payload;
    std::size_t offset{0};
    std::uint64_t deadline_ns{0};
};

struct PendingDataOffer {
    zwlr_data_control_offer_v1 *proxy{nullptr};
    std::vector<std::string> mime_types;
};

struct DisplayPrepareState {
    bool prepared{false};
    bool need_pollout{false};
};

class WaylandInputDriver {
public:
    explicit WaylandInputDriver(std::string wayland_display);
    ~WaylandInputDriver();

    WaylandInputDriver(const WaylandInputDriver &) = delete;
    WaylandInputDriver &operator=(const WaylandInputDriver &) = delete;

    bool EnsureConnected(int timeout_ms = 1000, std::string *diagnostic = nullptr);
    void Disconnect() noexcept;

    int DisplayFd() const noexcept;
    DisplayPrepareState PrepareDisplayRead() noexcept;
    void CancelDisplayRead() noexcept;
    bool FlushDisplayNonBlocking(bool &out_would_block) noexcept;
    bool ReadAndDispatchEvents() noexcept;

    const std::vector<ActiveClipboardSend> &ActiveSends() const noexcept
    {
        return active_sends_;
    }

    void PumpActiveSends(std::uint64_t now_ns) noexcept;

    InputStatusInfo Status() const noexcept;

    bool PerformPointer(PointerOp op, std::int32_t x, std::int32_t y, PointerButton button,
                        double scroll_dx, double scroll_dy, std::string *diagnostic);
    bool PerformKeyboard(KeyboardOp op, std::string_view text, std::string_view key_name,
                         const std::vector<std::string> &modifiers, std::size_t &out_events_sent,
                         std::string *diagnostic);
    ClipboardReadStart BeginReadClipboard(std::string_view preferred_mime);
    bool WriteClipboard(std::string_view text, std::string_view mime_type, std::string *diagnostic);

    // Wayland listener callbacks (internal use)
    void OnRegistryGlobal(wl_registry *registry, std::uint32_t name, const char *interface,
                          std::uint32_t version);
    void OnOutputMode(std::uint32_t flags, std::int32_t width, std::int32_t height);
    void OnDataOffer(zwlr_data_control_offer_v1 *offer);
    void OnSelection(zwlr_data_control_offer_v1 *offer);
    void OnPrimarySelection(zwlr_data_control_offer_v1 *offer);
    void OnDataDeviceFinished();
    void OnSourceSend(zwlr_data_control_source_v1 *source, const char *mime_type, int fd);
    void OnSourceCancelled(zwlr_data_control_source_v1 *source);

private:
    struct KeyMapping {
        std::uint32_t evdev_code{0};
        bool shift{false};
        bool valid{false};
    };

    std::string ResolveDisplayName() const;
    bool FlushDisplayBounded(InputClock::time_point deadline, std::string *diagnostic);
    bool RoundtripBounded(InputClock::time_point deadline, std::string *diagnostic);
    bool SetupKeymap(std::string *diagnostic);
    bool LookupNamedKey(std::string_view key_name, std::uint32_t &out_evdev,
                        bool &out_shift) const noexcept;
    std::uint32_t ParseModifierMask(const std::vector<std::string> &modifiers,
                                    std::string *diagnostic) const;
    void SendKeyStroke(std::uint32_t evdev_code, std::uint32_t mod_mask);
    void AttachDataDevice() noexcept;
    void ClearSelectionOffer() noexcept;
    void ClearOwnSource() noexcept;
    void ClearActiveSends() noexcept;

    std::string configured_display_;
    wl_display *display_{nullptr};
    wl_registry *registry_{nullptr};
    wl_seat *seat_{nullptr};
    wl_output *output_{nullptr};
    zwp_virtual_keyboard_manager_v1 *vkbd_mgr_{nullptr};
    zwp_virtual_keyboard_v1 *vkbd_{nullptr};
    zwlr_virtual_pointer_manager_v1 *vptr_mgr_{nullptr};
    zwlr_virtual_pointer_v1 *vptr_{nullptr};
    zwlr_data_control_manager_v1 *data_ctrl_mgr_{nullptr};
    zwlr_data_control_device_v1 *data_dev_{nullptr};
    zwlr_data_control_source_v1 *own_source_{nullptr};

    xkb_context *xkb_ctx_{nullptr};
    xkb_keymap *xkb_keymap_{nullptr};
    std::uint32_t mod_shift_mask_{0};
    std::uint32_t mod_ctrl_mask_{0};
    std::uint32_t mod_alt_mask_{0};
    std::uint32_t mod_super_mask_{0};
    KeyMapping ascii_map_[128]{};

    std::uint32_t output_width_{1280};
    std::uint32_t output_height_{720};
    std::int32_t last_pointer_x_{0};
    std::int32_t last_pointer_y_{0};

    std::vector<std::unique_ptr<PendingDataOffer>> pending_offers_;
    std::unique_ptr<PendingDataOffer> selection_offer_;
    std::shared_ptr<const std::string> own_clipboard_payload_;
    std::string own_clipboard_mime_;
    std::vector<ActiveClipboardSend> active_sends_;
};

} // namespace prism::input
