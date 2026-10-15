#pragma once
#include "prism/ipc/wm_messages.hpp"
#include "prism/runtime/frame_packet.hpp"
#include "prism/runtime/owner_file_panel.hpp"
#include "prism/runtime/owner_task_panel.hpp"
#include "virtual-keyboard-unstable-v1-client-protocol.h"
#include "wlr-virtual-pointer-unstable-v1-client-protocol.h"
#include "wm_theme_control_p.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
#include <vector>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

namespace prism::tests::owner_task_probe {
using Point = prism::contracts::LogicalPoint;
using Rect = prism::contracts::LogicalRect;

void Require(bool condition, std::string_view detail)
{
    if (!condition) {
        throw std::runtime_error(std::string(detail));
    }
}

class Descriptor {
public:
    explicit Descriptor(int value) : value_(value)
    {
        Require(value_ >= 0, "Cannot create native probe descriptor");
    }

    ~Descriptor()
    {
        close(value_);
    }

    int Get() const
    {
        return value_;
    }

private:
    int value_;
};

class Input {
public:
    ~Input()
    {
        if (keyboard_) {
            zwp_virtual_keyboard_v1_destroy(keyboard_);
        }
        if (keyboard_manager_) {
            zwp_virtual_keyboard_manager_v1_destroy(keyboard_manager_);
        }
        if (pointer_) {
            zwlr_virtual_pointer_v1_destroy(pointer_);
        }
        if (pointer_manager_) {
            zwlr_virtual_pointer_manager_v1_destroy(pointer_manager_);
        }
        if (output_) {
            wl_output_destroy(output_);
        }
        if (seat_) {
            wl_seat_destroy(seat_);
        }
        if (registry_) {
            wl_registry_destroy(registry_);
        }
        if (display_) {
            wl_display_disconnect(display_);
        }
    }

    void Connect(const char *socket)
    {
        const auto *runtime = std::getenv("XDG_RUNTIME_DIR");
        Require(runtime && std::filesystem::path(runtime).filename().string().starts_with(
                               "prism-owner-task-"),
                "Owner-task input probe requires its isolated temporary runtime");
        Require(socket && *socket && std::string_view(socket).find('/') == std::string_view::npos,
                "Owner-task probe requires an isolated Wayland socket basename");
        display_ = wl_display_connect(socket);
        Require(display_, "Cannot connect native owner-task input");
        registry_ = wl_display_get_registry(display_);
        Require(registry_ && wl_registry_add_listener(registry_, &registry_listener_, this) == 0,
                "Cannot listen to native input registry");
        Roundtrip();
        Roundtrip();
        Require(pointer_manager_ && keyboard_manager_ && seat_ && output_ && width_ && height_ &&
                    scale_ == 1 && transform_ == WL_OUTPUT_TRANSFORM_NORMAL && outputs_ == 1,
                "Expected one normal scale-one output and both native virtual input protocols");

        pointer_ = zwlr_virtual_pointer_manager_v1_create_virtual_pointer_with_output(
            pointer_manager_, seat_, output_);
        keyboard_ =
            zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(keyboard_manager_, seat_);
        Require(pointer_ && keyboard_, "Cannot create native pointer/keyboard");
        PrepareKeyboard();
        Roundtrip();
        Move({0, 0});
    }

    void Click(Point point)
    {
        Move(point);
        zwlr_virtual_pointer_v1_button(pointer_, ++time_, 272, WL_POINTER_BUTTON_STATE_PRESSED);
        zwlr_virtual_pointer_v1_frame(pointer_);
        Roundtrip();
        zwlr_virtual_pointer_v1_button(pointer_, ++time_, 272, WL_POINTER_BUTTON_STATE_RELEASED);
        zwlr_virtual_pointer_v1_frame(pointer_);
        Roundtrip();
    }

    void Escape()
    {
        zwp_virtual_keyboard_v1_modifiers(keyboard_, 0, 0, 0, 0);
        zwp_virtual_keyboard_v1_key(keyboard_, ++time_, 1, WL_KEYBOARD_KEY_STATE_PRESSED);
        zwp_virtual_keyboard_v1_key(keyboard_, ++time_, 1, WL_KEYBOARD_KEY_STATE_RELEASED);
        Roundtrip();
    }

    void SelectAll()
    {
        zwp_virtual_keyboard_v1_modifiers(keyboard_, control_modifier_, 0, 0, 0);
        Key(30);
        zwp_virtual_keyboard_v1_modifiers(keyboard_, 0, 0, 0, 0);
        Roundtrip();
    }

    void Type(char character)
    {
        std::uint32_t key{};
        switch (character) {
        case 'n':
            key = 49;
            break;
        case 'e':
            key = 18;
            break;
        case 'w':
            key = 17;
            break;
        case 'm':
            key = 50;
            break;
        case 'd':
            key = 32;
            break;
        case '.':
            key = 52;
            break;
        default:
            Require(false, "Native filename fixture has an unsupported key");
        }
        Key(key);
    }

private:
    void Key(std::uint32_t key)
    {
        zwp_virtual_keyboard_v1_key(keyboard_, ++time_, key, WL_KEYBOARD_KEY_STATE_PRESSED);
        zwp_virtual_keyboard_v1_key(keyboard_, ++time_, key, WL_KEYBOARD_KEY_STATE_RELEASED);
        Roundtrip();
    }

    void Move(Point point)
    {
        Require(std::isfinite(point.x) && std::isfinite(point.y) && point.x >= 0 && point.y >= 0 &&
                    point.x < width_ && point.y < height_,
                "Native input point is outside the isolated output");
        zwlr_virtual_pointer_v1_motion_absolute(pointer_, ++time_, std::llround(point.x),
                                                std::llround(point.y), width_, height_);
        zwlr_virtual_pointer_v1_frame(pointer_);
        Roundtrip();
    }

    void Roundtrip()
    {
        Require(wl_display_roundtrip(display_) >= 0, "Native input roundtrip failed");
    }

    void PrepareKeyboard()
    {
        auto *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        Require(context, "Cannot create native XKB context");
        xkb_rule_names names{};
        names.layout = "us";
        auto *keymap = xkb_keymap_new_from_names(context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
        xkb_context_unref(context);
        Require(keymap, "Cannot prepare native keymap");
        const auto control = xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_CTRL);
        Require(control != XKB_MOD_INVALID && control < 32, "Native keymap has no Control mask");
        control_modifier_ = 1u << control;
        std::unique_ptr<char, decltype(&std::free)> text(
            xkb_keymap_get_as_string(keymap, XKB_KEYMAP_FORMAT_TEXT_V1), &std::free);
        xkb_keymap_unref(keymap);
        Require(bool(text), "Cannot serialize native keymap");

        const auto size = std::strlen(text.get()) + 1;
        Descriptor fd(memfd_create("prism-owner-task-keymap", MFD_CLOEXEC));
        std::size_t at = 0;
        while (at < size) {
            const auto written = write(fd.Get(), text.get() + at, size - at);
            if (written < 0 && errno == EINTR) {
                continue;
            }
            Require(written > 0, "Cannot write native keymap");
            at += static_cast<std::size_t>(written);
        }
        zwp_virtual_keyboard_v1_keymap(keyboard_, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd.Get(),
                                       static_cast<std::uint32_t>(size));
        Roundtrip();
    }

    static void Global(void *data, wl_registry *registry, std::uint32_t name, const char *interface,
                       std::uint32_t version)
    {
        auto &self = *static_cast<Input *>(data);
        if (std::strcmp(interface, wl_seat_interface.name) == 0 && !self.seat_) {
            self.seat_ = static_cast<wl_seat *>(
                wl_registry_bind(registry, name, &wl_seat_interface, std::min(version, 5u)));
        } else if (std::strcmp(interface, wl_output_interface.name) == 0) {
            ++self.outputs_;
            if (!self.output_) {
                self.output_ = static_cast<wl_output *>(
                    wl_registry_bind(registry, name, &wl_output_interface, std::min(version, 2u)));
                Require(wl_output_add_listener(self.output_, &output_listener_, &self) == 0,
                        "Cannot listen to native output geometry");
            }
        } else if (std::strcmp(interface, zwlr_virtual_pointer_manager_v1_interface.name) == 0 &&
                   version >= 2) {
            self.pointer_manager_ = static_cast<zwlr_virtual_pointer_manager_v1 *>(
                wl_registry_bind(registry, name, &zwlr_virtual_pointer_manager_v1_interface, 2));
        } else if (std::strcmp(interface, zwp_virtual_keyboard_manager_v1_interface.name) == 0) {
            self.keyboard_manager_ = static_cast<zwp_virtual_keyboard_manager_v1 *>(
                wl_registry_bind(registry, name, &zwp_virtual_keyboard_manager_v1_interface, 1));
        }
    }

    static void Remove(void *, wl_registry *, std::uint32_t)
    {
    }

    static void Geometry(void *data, wl_output *, std::int32_t, std::int32_t, std::int32_t,
                         std::int32_t, std::int32_t, const char *, const char *,
                         std::int32_t transform)
    {
        static_cast<Input *>(data)->transform_ = transform;
    }

    static void Mode(void *data, wl_output *, std::uint32_t flags, std::int32_t width,
                     std::int32_t height, std::int32_t)
    {
        if (flags & WL_OUTPUT_MODE_CURRENT) {
            auto &self = *static_cast<Input *>(data);
            self.width_ = width;
            self.height_ = height;
        }
    }

    static void Done(void *, wl_output *)
    {
    }

    static void Scale(void *data, wl_output *, std::int32_t scale)
    {
        static_cast<Input *>(data)->scale_ = scale;
    }

    inline static const wl_registry_listener registry_listener_{Global, Remove};
    inline static const wl_output_listener output_listener_{Geometry, Mode, Done, Scale};
    wl_display *display_{};
    wl_registry *registry_{};
    wl_seat *seat_{};
    wl_output *output_{};
    zwlr_virtual_pointer_manager_v1 *pointer_manager_{};
    zwlr_virtual_pointer_v1 *pointer_{};
    zwp_virtual_keyboard_manager_v1 *keyboard_manager_{};
    zwp_virtual_keyboard_v1 *keyboard_{};
    std::uint32_t time_{1000}, width_{}, height_{}, outputs_{};
    std::uint32_t control_modifier_{};
    std::int32_t scale_{1}, transform_{};
};

nlohmann::json Query(std::string_view command)
{
    const auto *runtime = std::getenv("XDG_RUNTIME_DIR");
    Require(runtime, "Native tree query has no runtime directory");
    const auto path = (std::filesystem::path(runtime) / "prism-ipc.sock").string();
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    Require(path.size() < sizeof(address.sun_path), "Native IPC path is too long");
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    Descriptor fd(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    const timeval timeout{1, 0};
    Require(setsockopt(fd.Get(), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0 &&
                setsockopt(fd.Get(), SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) == 0,
            "Cannot bound native IPC query");
    Require(connect(fd.Get(), reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0,
            "Cannot connect isolated WM tree IPC");
    std::string request(command);
    request.push_back('\n');
    Require(write(fd.Get(), request.data(), request.size()) == static_cast<ssize_t>(request.size()),
            "Cannot request isolated WM tree");

    std::string response;
    std::array<char, 4096> buffer;
    for (;;) {
        const auto count = read(fd.Get(), buffer.data(), buffer.size());
        if (count < 0 && errno == EINTR) {
            continue;
        }
        Require(count >= 0, "Native tree query timed out or failed");
        if (!count) {
            break;
        }
        response.append(buffer.data(), static_cast<std::size_t>(count));
        Require(response.size() <= 1024 * 1024, "Native tree query exceeded its size bound");
    }
    return nlohmann::json::parse(response);
}

prism::ipc::TreeMessage Tree()
{
    return Query("get_tree").get<prism::ipc::TreeMessage>();
}

prism::ipc::StatusReply WmStatus()
{
    const auto status = Query("status").get<prism::ipc::StatusReply>();
    const auto receipt = wm_theme_control::ReadReceipt();
    Require(status.status == "ok" && status.theme.id == receipt.theme_id &&
                status.theme.generation == receipt.generation &&
                status.theme.color_scheme == receipt.color_scheme,
            "Live WM theme differs from the controlled compiled theme receipt");
    return status;
}

struct WmMotionEvidence {
    std::uint64_t modal_samples{}, projected_samples{}, animating_samples{}, blocked_samples{},
        settled_samples{};
    std::vector<prism::ipc::WindowPresentationMessage> samples;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(WmMotionEvidence, modal_samples, projected_samples,
                                   animating_samples, blocked_samples, settled_samples, samples)

WmMotionEvidence MotionEvidence(std::vector<prism::ipc::WindowPresentationMessage> samples,
                                bool required = true)
{
    Require(samples.size() <= 64, "WM modal motion samples exceeded their bounded evidence size");
    WmMotionEvidence result;
    result.samples = std::move(samples);
    bool opening_blocked = false;
    for (const auto &sample : result.samples) {
        Require(sample.kind == "dialog" && sample.modal && sample.mapped && sample.visible,
                "WM motion evidence contains an inactive or nonmodal dialog");
        ++result.modal_samples;
        result.projected_samples += sample.projected;
        result.animating_samples += sample.animating;
        result.blocked_samples += !sample.input_ready;
        result.settled_samples += sample.projected && sample.input_ready && !sample.animating;
        opening_blocked |= sample.projected && sample.animating && !sample.input_ready;
    }
    Require(!required || (opening_blocked && result.settled_samples),
            "WM dialog did not prove projected blocked motion and projected settled input");
    return result;
}

struct CloseEndpoint {
    std::string app_id, outcome;
    bool dialog_seen{}, motion_seen{}, dialog_absent{}, parent_present{}, parent_native_ready{},
        owner_retired{};
    std::uint64_t output_buffer_commits_before{}, output_buffer_commits_after{},
        commit_successes_before{}, commit_successes_after{};
    std::optional<prism::ipc::WindowPresentationMessage> parent;
};

void to_json(nlohmann::json &value, const CloseEndpoint &endpoint)
{
    value = {
        {"app_id", endpoint.app_id},
        {"outcome", endpoint.outcome},
        {"dialog_seen", endpoint.dialog_seen},
        {"motion_seen", endpoint.motion_seen},
        {"dialog_absent", endpoint.dialog_absent},
        {"parent_present", endpoint.parent_present},
        {"parent_native_ready", endpoint.parent_native_ready},
        {"owner_retired", endpoint.owner_retired},
        {"output_buffer_commits_before", endpoint.output_buffer_commits_before},
        {"output_buffer_commits_after", endpoint.output_buffer_commits_after},
        {"commit_successes_before", endpoint.commit_successes_before},
        {"commit_successes_after", endpoint.commit_successes_after},
        {"parent", endpoint.parent ? nlohmann::json(*endpoint.parent) : nlohmann::json(nullptr)}};
}

void from_json(const nlohmann::json &value, CloseEndpoint &endpoint)
{
    value.at("app_id").get_to(endpoint.app_id);
    value.at("outcome").get_to(endpoint.outcome);
    value.at("dialog_seen").get_to(endpoint.dialog_seen);
    value.at("motion_seen").get_to(endpoint.motion_seen);
    value.at("dialog_absent").get_to(endpoint.dialog_absent);
    value.at("parent_present").get_to(endpoint.parent_present);
    value.at("parent_native_ready").get_to(endpoint.parent_native_ready);
    value.at("owner_retired").get_to(endpoint.owner_retired);
    value.at("output_buffer_commits_before").get_to(endpoint.output_buffer_commits_before);
    value.at("output_buffer_commits_after").get_to(endpoint.output_buffer_commits_after);
    value.at("commit_successes_before").get_to(endpoint.commit_successes_before);
    value.at("commit_successes_after").get_to(endpoint.commit_successes_after);

    const auto &parent = value.at("parent");
    if (parent.is_null()) {
        endpoint.parent.reset();
    } else {
        endpoint.parent = parent.get<prism::ipc::WindowPresentationMessage>();
    }
}

bool SamePresentationFlags(const prism::ipc::WindowPresentationMessage &left,
                           const prism::ipc::WindowPresentationMessage &right)
{
    return left.app_id == right.app_id && left.kind == right.kind &&
           left.instance == right.instance && left.modal == right.modal &&
           left.mapped == right.mapped && left.visible == right.visible &&
           left.input_ready == right.input_ready && left.projected == right.projected &&
           left.animating == right.animating;
}

class WmPresentationTrace {
public:
    void Observe(std::string_view app)
    {
        status_ = WmStatus();
        parent_.reset();
        dialog_present_ = false;
        owner_present_ = false;
        for (const auto &window : status_.window_presentations) {
            if (window.app_id != app) {
                continue;
            }
            owner_present_ = true;
            if (window.kind == "toplevel") {
                Require(!parent_, "WM diagnostic identity matched multiple parent windows");
                parent_ = window;
                continue;
            }
            if (window.kind != "dialog") {
                continue;
            }
            dialog_present_ = true;
            if (!window.modal || !window.mapped || !window.visible) {
                continue;
            }
            if (!previous_ || !SamePresentationFlags(*previous_, window)) {
                Require(samples.size() < 64, "WM modal trace exceeded its sample bound");
                samples.push_back(window);
                previous_ = window;
            }
            dialog_seen_ = true;
            cycle_pending_ = true;
            motion_seen_ |= window.projected && window.animating && !window.input_ready;
            before_buffers_ = status_.performance.scheduling.output_buffer_commits;
            before_successes_ = status_.performance.commit_successes;
        }
        if (!dialog_present_) {
            previous_.reset();
        }
        if (!retiring_ && cycle_pending_ && NativeReady() && OutputAdvanced()) {
            close_endpoints.push_back(Endpoint(app, "restored-native", false));
            cycle_pending_ = false;
            dialog_seen_ = motion_seen_ = false;
        }
    }

    bool NativeReady() const
    {
        return !dialog_present_ && parent_ && parent_->mapped && parent_->visible &&
               parent_->input_ready && !parent_->projected && !parent_->animating &&
               (!cycle_pending_ || OutputAdvanced());
    }

    void BeginRetirement(std::string_view app)
    {
        Observe(app);
        retiring_ = true;
        if (owner_present_) {
            before_buffers_ = status_.performance.scheduling.output_buffer_commits;
            before_successes_ = status_.performance.commit_successes;
        }
        // Preserve actual modal observations even when an SDK endpoint has
        // already retired the logical provider before the parent closes.
        dialog_seen_ |= !samples.empty();
        for (const auto &sample : samples) {
            motion_seen_ |= sample.projected && sample.animating && !sample.input_ready;
        }
    }

    void Retired(std::string_view app)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        for (;;) {
            Observe(app);
            if (!owner_present_ && !dialog_present_ && OutputAdvanced()) {
                close_endpoints.push_back(Endpoint(app, "owner-retired", true));
                cycle_pending_ = false;
                return;
            }
            Require(std::chrono::steady_clock::now() < deadline,
                    "Closed owner did not retire its WM windows and commit an output buffer");
            poll(nullptr, 0, 10);
        }
    }

    std::vector<prism::ipc::WindowPresentationMessage> samples;
    std::vector<CloseEndpoint> close_endpoints;

private:
    bool OutputAdvanced() const
    {
        return status_.performance.scheduling.output_buffer_commits > before_buffers_ &&
               status_.performance.commit_successes > before_successes_;
    }

    CloseEndpoint Endpoint(std::string_view app, std::string_view outcome, bool retired) const
    {
        return {std::string(app),
                std::string(outcome),
                dialog_seen_,
                motion_seen_,
                !dialog_present_,
                bool(parent_),
                NativeReady(),
                retired,
                before_buffers_,
                status_.performance.scheduling.output_buffer_commits,
                before_successes_,
                status_.performance.commit_successes,
                parent_};
    }

    prism::ipc::StatusReply status_;
    std::optional<prism::ipc::WindowPresentationMessage> parent_, previous_;
    bool dialog_present_{}, owner_present_{}, dialog_seen_{}, motion_seen_{}, cycle_pending_{},
        retiring_{};
    std::uint64_t before_buffers_{}, before_successes_{};
};

void RequireCloseEndpoints(const std::vector<CloseEndpoint> &endpoints, std::size_t expected = 0)
{
    Require(!endpoints.empty() && (!expected || endpoints.size() == expected),
            "WM close evidence lacks the expected native presentation endpoint count");
    for (const auto &endpoint : endpoints) {
        const bool restored = endpoint.outcome == "restored-native" && endpoint.parent_present &&
                              endpoint.parent_native_ready && !endpoint.owner_retired &&
                              endpoint.parent && endpoint.parent->input_ready &&
                              !endpoint.parent->projected && !endpoint.parent->animating;
        const bool retired = endpoint.outcome == "owner-retired" && endpoint.owner_retired &&
                             !endpoint.parent_present && !endpoint.parent_native_ready &&
                             !endpoint.parent;
        Require(endpoint.dialog_absent && (restored || retired) &&
                    endpoint.output_buffer_commits_after > endpoint.output_buffer_commits_before &&
                    endpoint.commit_successes_after > endpoint.commit_successes_before,
                "WM close endpoint lacks native restoration/retirement and output commit proof");
    }
}

void DumpFrameRequest(std::string_view name,
                      const std::shared_ptr<const prism::runtime::FramePacket> &frame)
{
    std::cerr << ' ' << name << "[present=" << bool(frame);
    if (frame) {
        const auto &request = frame->popup_surface_request;
        std::cerr << ",sequence=" << frame->sequence << ",request=" << bool(request);
        if (request) {
            std::cerr << ",kind=" << static_cast<int>(request->kind)
                      << ",desired_geometry=" << request->desired_geometry.width << 'x'
                      << request->desired_geometry.height;
        }
    }
    std::cerr << ']';
}

std::optional<prism::ipc::WindowPresentationMessage> Presentation(std::string_view app,
                                                                  std::string_view kind)
{
    const auto status = WmStatus();
    std::optional<prism::ipc::WindowPresentationMessage> result;
    for (const auto &window : status.window_presentations) {
        if (window.app_id == app && window.kind == kind && window.mapped && window.visible) {
            Require(!result, "Native diagnostic identity matched multiple visible windows");
            result = window;
        }
    }
    return result;
}

bool PresentationReady(std::string_view app, std::string_view kind)
{
    const auto state = Presentation(app, kind);
    return state && state->input_ready && !state->animating &&
           (kind != "dialog" || (state->modal && state->projected));
}

std::optional<Rect> FindOwner(const prism::ipc::TreeNodeMessage &node, std::string_view app)
{
    if (node.app_id && *node.app_id == app && node.visible.value_or(true) && node.committed_rect) {
        const auto &bounds = *node.committed_rect;
        return Rect{bounds.x, bounds.y, bounds.width, bounds.height};
    }
    if (node.nodes) {
        for (const auto &child : *node.nodes) {
            if (const auto result = FindOwner(child, app)) {
                return result;
            }
        }
    }
    return {};
}

} // namespace prism::tests::owner_task_probe
