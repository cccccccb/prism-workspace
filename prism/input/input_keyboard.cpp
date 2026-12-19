#include "input_wayland_p.hpp"

#include <array>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#include <utility>

namespace prism::input {

namespace {

constexpr int kKeyboardRoundtripTimeoutMs = 1200;
constexpr std::size_t kMaxTypeTextChars = 1024U;
constexpr std::size_t kKeyFlushStride = 32U;

struct NamedKeyEntry {
    std::string_view name;
    xkb_keysym_t sym;
};

constexpr std::array<NamedKeyEntry, 29> kNamedKeys = {{
    {"return", XKB_KEY_Return},
    {"enter", XKB_KEY_Return},
    {"escape", XKB_KEY_Escape},
    {"esc", XKB_KEY_Escape},
    {"tab", XKB_KEY_Tab},
    {"backspace", XKB_KEY_BackSpace},
    {"delete", XKB_KEY_Delete},
    {"del", XKB_KEY_Delete},
    {"space", XKB_KEY_space},
    {"left", XKB_KEY_Left},
    {"right", XKB_KEY_Right},
    {"up", XKB_KEY_Up},
    {"down", XKB_KEY_Down},
    {"home", XKB_KEY_Home},
    {"end", XKB_KEY_End},
    {"page_up", XKB_KEY_Page_Up},
    {"page_down", XKB_KEY_Page_Down},
    {"f1", XKB_KEY_F1},
    {"f2", XKB_KEY_F2},
    {"f3", XKB_KEY_F3},
    {"f4", XKB_KEY_F4},
    {"f5", XKB_KEY_F5},
    {"f6", XKB_KEY_F6},
    {"f7", XKB_KEY_F7},
    {"f8", XKB_KEY_F8},
    {"f9", XKB_KEY_F9},
    {"f10", XKB_KEY_F10},
    {"f11", XKB_KEY_F11},
    {"f12", XKB_KEY_F12},
}};

std::uint32_t MonotonicMs() noexcept
{
    return static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(InputClock::now().time_since_epoch())
            .count());
}

std::string LowerAscii(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    for (const char c : input) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

bool FindEvdevForKeysym(xkb_keymap *keymap, xkb_keysym_t target, std::uint32_t &out_evdev,
                        bool &out_shift) noexcept
{
    const xkb_keycode_t min_kc = xkb_keymap_min_keycode(keymap);
    const xkb_keycode_t max_kc = xkb_keymap_max_keycode(keymap);

    for (xkb_level_index_t level = 0; level < 2U; ++level) {
        for (xkb_keycode_t kc = min_kc; kc <= max_kc; ++kc) {
            if (kc < 8U) {
                continue;
            }
            const xkb_keysym_t *syms = nullptr;
            const int count = xkb_keymap_key_get_syms_by_level(keymap, kc, 0, level, &syms);
            for (int i = 0; i < count; ++i) {
                if (syms[i] == target) {
                    out_evdev = kc - 8U;
                    out_shift = (level == 1U);
                    return true;
                }
            }
        }
    }

    return false;
}

std::uint32_t ModBit(xkb_keymap *keymap, const char *name) noexcept
{
    const xkb_mod_index_t idx = xkb_keymap_mod_get_index(keymap, name);
    return (idx == XKB_MOD_INVALID) ? 0U : (1U << idx);
}

} // namespace

bool WaylandInputDriver::SetupKeymap(std::string *diagnostic)
{
    xkb_ctx_ = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!xkb_ctx_) {
        if (diagnostic) {
            *diagnostic = "Failed to initialize xkb_context";
        }
        return false;
    }

    xkb_rule_names names{};
    names.layout = "us";
    xkb_keymap_ = xkb_keymap_new_from_names(xkb_ctx_, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!xkb_keymap_) {
        if (diagnostic) {
            *diagnostic = "Failed to compile US xkb_keymap";
        }
        return false;
    }

    mod_shift_mask_ = ModBit(xkb_keymap_, XKB_MOD_NAME_SHIFT);
    mod_ctrl_mask_ = ModBit(xkb_keymap_, XKB_MOD_NAME_CTRL);
    mod_alt_mask_ = ModBit(xkb_keymap_, XKB_MOD_NAME_ALT);
    mod_super_mask_ = ModBit(xkb_keymap_, XKB_MOD_NAME_LOGO);

    for (auto &entry : ascii_map_) {
        entry = {};
    }
    for (int ch = 32; ch < 127; ++ch) {
        std::uint32_t evdev = 0;
        bool shift = false;
        if (FindEvdevForKeysym(xkb_keymap_, static_cast<xkb_keysym_t>(ch), evdev, shift)) {
            ascii_map_[ch] = {evdev, shift, true};
        }
    }
    {
        std::uint32_t evdev = 0;
        bool shift = false;
        if (FindEvdevForKeysym(xkb_keymap_, XKB_KEY_Return, evdev, shift)) {
            ascii_map_['\n'] = {evdev, shift, true};
        }
        if (FindEvdevForKeysym(xkb_keymap_, XKB_KEY_Tab, evdev, shift)) {
            ascii_map_['\t'] = {evdev, shift, true};
        }
    }

    char *keymap_str = xkb_keymap_get_as_string(xkb_keymap_, XKB_KEYMAP_FORMAT_TEXT_V1);
    if (!keymap_str) {
        if (diagnostic) {
            *diagnostic = "Failed to serialize xkb_keymap";
        }
        return false;
    }

    const std::size_t keymap_size = std::strlen(keymap_str) + 1U;
    const int fd = ::memfd_create("prism-inputd-keymap", MFD_CLOEXEC);
    if (fd < 0) {
        std::free(keymap_str);
        if (diagnostic) {
            *diagnostic = "memfd_create failed for keymap";
        }
        return false;
    }

    const ssize_t wrote = ::write(fd, keymap_str, keymap_size);
    std::free(keymap_str);
    if (wrote != static_cast<ssize_t>(keymap_size)) {
        ::close(fd);
        if (diagnostic) {
            *diagnostic = "Failed writing XKB keymap to memfd";
        }
        return false;
    }

    zwp_virtual_keyboard_v1_keymap(vkbd_, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd,
                                   static_cast<std::uint32_t>(keymap_size));
    ::close(fd);
    return true;
}

bool WaylandInputDriver::LookupNamedKey(std::string_view key_name, std::uint32_t &out_evdev,
                                        bool &out_shift) const noexcept
{
    if (key_name.size() == 1U) {
        const unsigned char ch = static_cast<unsigned char>(key_name[0]);
        if (ch < 128U && ascii_map_[ch].valid) {
            out_evdev = ascii_map_[ch].evdev_code;
            out_shift = ascii_map_[ch].shift;
            return true;
        }
    }

    const std::string lowered = LowerAscii(key_name);
    for (const auto &entry : kNamedKeys) {
        if (entry.name == lowered) {
            return FindEvdevForKeysym(xkb_keymap_, entry.sym, out_evdev, out_shift);
        }
    }

    const xkb_keysym_t sym =
        xkb_keysym_from_name(std::string(key_name).c_str(), XKB_KEYSYM_CASE_INSENSITIVE);
    if (sym != XKB_KEY_NoSymbol) {
        return FindEvdevForKeysym(xkb_keymap_, sym, out_evdev, out_shift);
    }

    return false;
}

std::uint32_t WaylandInputDriver::ParseModifierMask(const std::vector<std::string> &modifiers,
                                                    std::string *diagnostic) const
{
    std::uint32_t mask = 0;
    for (const auto &mod : modifiers) {
        const std::string lower = LowerAscii(mod);
        if (lower == "shift") {
            mask |= mod_shift_mask_;
        } else if (lower == "ctrl" || lower == "control") {
            mask |= mod_ctrl_mask_;
        } else if (lower == "alt" || lower == "mod1") {
            mask |= mod_alt_mask_;
        } else if (lower == "super" || lower == "logo" || lower == "meta" || lower == "mod4") {
            mask |= mod_super_mask_;
        } else {
            if (diagnostic) {
                *diagnostic =
                    "Unsupported modifier '" + mod + "'; expected shift, ctrl, alt, or super";
            }
            return UINT32_MAX;
        }
    }
    return mask;
}

void WaylandInputDriver::SendKeyStroke(std::uint32_t evdev_code, std::uint32_t mod_mask)
{
    const std::uint32_t now = MonotonicMs();
    if (mod_mask != 0U) {
        zwp_virtual_keyboard_v1_modifiers(vkbd_, mod_mask, 0U, 0U, 0U);
    }
    zwp_virtual_keyboard_v1_key(vkbd_, now, evdev_code, WL_KEYBOARD_KEY_STATE_PRESSED);
    zwp_virtual_keyboard_v1_key(vkbd_, now + 5U, evdev_code, WL_KEYBOARD_KEY_STATE_RELEASED);
    if (mod_mask != 0U) {
        zwp_virtual_keyboard_v1_modifiers(vkbd_, 0U, 0U, 0U, 0U);
    }
}

bool WaylandInputDriver::PerformKeyboard(KeyboardOp op, std::string_view text,
                                         std::string_view key_name,
                                         const std::vector<std::string> &modifiers,
                                         std::size_t &out_events_sent, std::string *diagnostic)
{
    out_events_sent = 0;
    if (!EnsureConnected(kKeyboardRoundtripTimeoutMs, diagnostic)) {
        return false;
    }
    if (!vkbd_) {
        if (diagnostic) {
            *diagnostic = "Compositor does not expose zwp_virtual_keyboard_manager_v1";
        }
        return false;
    }

    const auto deadline =
        InputClock::now() + std::chrono::milliseconds(kKeyboardRoundtripTimeoutMs);

    if (op == KeyboardOp::TypeText) {
        if (text.empty()) {
            if (diagnostic) {
                *diagnostic = "Parameter 'text' must be non-empty for op='type_text'";
            }
            return false;
        }
        if (text.size() > kMaxTypeTextChars) {
            if (diagnostic) {
                *diagnostic = "type_text exceeds 1024-character limit; use prism_clipboard_set + "
                              "shortcut Ctrl+V for large payloads";
            }
            return false;
        }
        for (const char ch : text) {
            const unsigned char uch = static_cast<unsigned char>(ch);
            if (uch >= 128U || !ascii_map_[uch].valid) {
                if (diagnostic) {
                    *diagnostic = "type_text only supports printable ASCII, '\\n', and '\\t'; use "
                                  "prism_clipboard_set + shortcut Ctrl+V for Unicode text";
                }
                return false;
            }
            const std::uint32_t mask = ascii_map_[uch].shift ? mod_shift_mask_ : 0U;
            SendKeyStroke(ascii_map_[uch].evdev_code, mask);
            ++out_events_sent;
            if ((out_events_sent % kKeyFlushStride) == 0U &&
                !FlushDisplayBounded(deadline, diagnostic)) {
                Disconnect();
                return false;
            }
        }
    } else {
        if (key_name.empty()) {
            if (diagnostic) {
                *diagnostic = "Parameter 'key' is required for op='key' or 'shortcut'";
            }
            return false;
        }
        const std::uint32_t mod_mask = ParseModifierMask(modifiers, diagnostic);
        if (mod_mask == UINT32_MAX) {
            return false;
        }
        std::uint32_t evdev = 0;
        bool need_shift = false;
        if (!LookupNamedKey(key_name, evdev, need_shift)) {
            if (diagnostic) {
                *diagnostic = "Unknown key name '" + std::string(key_name) + "'";
            }
            return false;
        }
        const std::uint32_t effective_mods = mod_mask | (need_shift ? mod_shift_mask_ : 0U);
        SendKeyStroke(evdev, effective_mods);
        out_events_sent = 1U;
    }

    if (!RoundtripBounded(deadline, diagnostic)) {
        Disconnect();
        return false;
    }
    return true;
}

} // namespace prism::input
