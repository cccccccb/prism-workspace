#include "fixtures/wm_theme_fixture.hpp"
#include "prism/wm/compositor.hpp"
#include "prism/wm/wlr_server.hpp"
#include "xdg-dialog-v1-client.h"
#include "xdg-shell-client-protocol.h"

extern "C" {
#include <wlr/interfaces/wlr_keyboard.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
}

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon-names.h>
#include <xkbcommon/xkbcommon.h>

namespace {
using namespace prism;

void Require(bool condition, const char *message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

enum class Command {
    None,
    Dialog,
    ExtraModal,
    Nested,
    Other,
    OtherDialog,
    Barrier,
    ParentlessHint,
    CloseDialog,
    CloseParent,
    DestroyInertDialog,
    Duplicate,
    Stop
};

struct Observations {
    std::atomic<Command> command{};
    std::atomic<bool> ready{}, failed{}, stopped{};
    std::array<std::atomic<unsigned>, 4> ids{}, configured{}, closed{};
    std::array<std::atomic<unsigned>, 4> pointer_buttons{}, keyboard_keys{};
    std::atomic<unsigned> barriers{};
    std::atomic<std::uint32_t> protocol_error{};
};

struct Buffer {
    wl_buffer *native{};
    void *pixels{MAP_FAILED};
    std::size_t size{};

    ~Buffer()
    {
        if (native) {
            wl_buffer_destroy(native);
        }
        if (pixels != MAP_FAILED) {
            munmap(pixels, size);
        }
    }
};

class Client {
    struct Surface {
        Client *owner{};
        unsigned index{};
        wl_surface *native{};
        xdg_surface *xdg{};
        xdg_toplevel *top{};
        xdg_dialog_v1 *dialog{};
        int width{300}, height{180};
    };

public:
    Client(std::string socket, Observations &seen) : socket_(std::move(socket)), seen_(seen)
    {
        for (unsigned i = 0; i < surfaces_.size(); ++i) {
            surfaces_[i].owner = this;
            surfaces_[i].index = i;
        }
    }

    void Run() noexcept
    {
        try {
            display_ = wl_display_connect(socket_.c_str());
            Require(display_, "Cannot connect dialog client");
            registry_ = wl_display_get_registry(display_);
            static const wl_registry_listener listener{Global, Removed};
            wl_registry_add_listener(registry_, &listener, this);
            Require(wl_display_roundtrip(display_) >= 0 && wl_display_roundtrip(display_) >= 0,
                    "Cannot receive dialog globals");
            Require(compositor_ && shm_ && shell_ && manager_ && seat_, "Missing dialog globals");
            Create(0, nullptr, false);
            seen_.ready = true;
            while (true) {
                const auto command = seen_.command.exchange(Command::None);
                if (command == Command::Stop) {
                    break;
                }
                Process(command);
                if (!Pump()) {
                    const wl_interface *interface{};
                    const auto error = wl_display_get_protocol_error(display_, &interface, nullptr);
                    if (interface && std::strcmp(interface->name, "xdg_wm_dialog_v1") == 0) {
                        seen_.protocol_error = error + 1;
                        break;
                    }
                    throw std::runtime_error("Dialog client transport failed");
                }
            }
        } catch (const std::exception &error) {
            std::fprintf(stderr, "dialog client: %s\n", error.what());
            seen_.failed = true;
        }
        Close();
        seen_.stopped = true;
    }

private:
    static void Global(void *data, wl_registry *registry, std::uint32_t name, const char *interface,
                       std::uint32_t version)
    {
        auto &self = *static_cast<Client *>(data);
        if (std::strcmp(interface, "wl_compositor") == 0) {
            self.compositor_ = static_cast<wl_compositor *>(
                wl_registry_bind(registry, name, &wl_compositor_interface, 4));
        } else if (std::strcmp(interface, "wl_shm") == 0) {
            self.shm_ =
                static_cast<wl_shm *>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
        } else if (std::strcmp(interface, "xdg_wm_base") == 0) {
            self.shell_ = static_cast<xdg_wm_base *>(
                wl_registry_bind(registry, name, &xdg_wm_base_interface, std::min(version, 3u)));
            static const xdg_wm_base_listener listener{Ping};
            xdg_wm_base_add_listener(self.shell_, &listener, &self);
        } else if (std::strcmp(interface, "xdg_wm_dialog_v1") == 0) {
            self.manager_ = static_cast<xdg_wm_dialog_v1 *>(
                wl_registry_bind(registry, name, &xdg_wm_dialog_v1_interface, 1));
        } else if (std::strcmp(interface, "wl_seat") == 0) {
            self.seat_ =
                static_cast<wl_seat *>(wl_registry_bind(registry, name, &wl_seat_interface, 1));
            static const wl_seat_listener listener{Capabilities, SeatName};
            wl_seat_add_listener(self.seat_, &listener, &self);
        }
    }

    static void Removed(void *, wl_registry *, std::uint32_t)
    {
    }

    static void Capabilities(void *data, wl_seat *seat, std::uint32_t capabilities)
    {
        auto &self = *static_cast<Client *>(data);
        if ((capabilities & WL_SEAT_CAPABILITY_POINTER) && !self.pointer_) {
            self.pointer_ = wl_seat_get_pointer(seat);
            static const auto listener = PointerEvents();
            wl_pointer_add_listener(self.pointer_, &listener, &self);
        }
        if ((capabilities & WL_SEAT_CAPABILITY_KEYBOARD) && !self.keyboard_) {
            self.keyboard_ = wl_seat_get_keyboard(seat);
            static const auto listener = KeyboardEvents();
            wl_keyboard_add_listener(self.keyboard_, &listener, &self);
        }
    }

    static wl_pointer_listener PointerEvents()
    {
        wl_pointer_listener listener{};
        listener.enter = PointerEnter;
        listener.leave = PointerLeave;
        listener.motion = PointerMotion;
        listener.button = PointerButton;
        listener.axis = PointerAxis;
        return listener;
    }

    static wl_keyboard_listener KeyboardEvents()
    {
        wl_keyboard_listener listener{};
        listener.keymap = Keymap;
        listener.enter = KeyboardEnter;
        listener.leave = KeyboardLeave;
        listener.key = KeyboardKey;
        listener.modifiers = KeyboardModifiers;
        return listener;
    }

    unsigned SurfaceIndex(wl_surface *surface) const
    {
        for (unsigned i = 0; i < surfaces_.size(); ++i) {
            if (surfaces_[i].native == surface) {
                return i;
            }
        }
        return static_cast<unsigned>(surfaces_.size());
    }

    static void PointerEnter(void *data, wl_pointer *, std::uint32_t, wl_surface *surface,
                             wl_fixed_t, wl_fixed_t)
    {
        auto &self = *static_cast<Client *>(data);
        self.pointer_focus_ = self.SurfaceIndex(surface);
    }

    static void PointerLeave(void *data, wl_pointer *, std::uint32_t, wl_surface *)
    {
        static_cast<Client *>(data)->pointer_focus_ = 4;
    }

    static void PointerMotion(void *, wl_pointer *, std::uint32_t, wl_fixed_t, wl_fixed_t)
    {
    }

    static void PointerButton(void *data, wl_pointer *, std::uint32_t, std::uint32_t, std::uint32_t,
                              std::uint32_t)
    {
        auto &self = *static_cast<Client *>(data);
        if (self.pointer_focus_ < self.surfaces_.size()) {
            ++self.seen_.pointer_buttons[self.pointer_focus_];
        }
    }

    static void PointerAxis(void *, wl_pointer *, std::uint32_t, std::uint32_t, wl_fixed_t)
    {
    }

    static void Keymap(void *, wl_keyboard *, std::uint32_t, int fd, std::uint32_t)
    {
        close(fd);
    }

    static void KeyboardEnter(void *data, wl_keyboard *, std::uint32_t, wl_surface *surface,
                              wl_array *)
    {
        auto &self = *static_cast<Client *>(data);
        self.keyboard_focus_ = self.SurfaceIndex(surface);
    }

    static void KeyboardLeave(void *data, wl_keyboard *, std::uint32_t, wl_surface *)
    {
        static_cast<Client *>(data)->keyboard_focus_ = 4;
    }

    static void KeyboardKey(void *data, wl_keyboard *, std::uint32_t, std::uint32_t, std::uint32_t,
                            std::uint32_t state)
    {
        auto &self = *static_cast<Client *>(data);
        if (state == WL_KEYBOARD_KEY_STATE_PRESSED &&
            self.keyboard_focus_ < self.surfaces_.size()) {
            ++self.seen_.keyboard_keys[self.keyboard_focus_];
        }
    }

    static void KeyboardModifiers(void *, wl_keyboard *, std::uint32_t, std::uint32_t,
                                  std::uint32_t, std::uint32_t, std::uint32_t)
    {
    }

    static void SeatName(void *, wl_seat *, const char *)
    {
    }

    static void Ping(void *, xdg_wm_base *shell, std::uint32_t serial)
    {
        xdg_wm_base_pong(shell, serial);
    }

    static void ToplevelConfigure(void *data, xdg_toplevel *, std::int32_t width,
                                  std::int32_t height, wl_array *)
    {
        auto &surface = *static_cast<Surface *>(data);
        if (width > 0 && height > 0) {
            surface.width = width;
            surface.height = height;
        }
    }

    static void ToplevelClose(void *data, xdg_toplevel *)
    {
        auto &surface = *static_cast<Surface *>(data);
        ++surface.owner->seen_.closed[surface.index];
    }

    static void Configure(void *data, xdg_surface *native, std::uint32_t serial)
    {
        auto &surface = *static_cast<Surface *>(data);
        xdg_surface_ack_configure(native, serial);
        surface.owner->Attach(surface);
        ++surface.owner->seen_.configured[surface.index];
    }

    void Attach(Surface &surface)
    {
        auto buffer = std::make_unique<Buffer>();
        buffer->size = std::size_t(surface.width) * surface.height * 4;
        const int fd = memfd_create("prism-dialog-test", MFD_CLOEXEC);
        Require(fd >= 0, "Cannot create dialog SHM fd");
        if (ftruncate(fd, off_t(buffer->size)) < 0) {
            close(fd);
            throw std::runtime_error("Cannot size dialog buffer");
        }
        buffer->pixels = mmap(nullptr, buffer->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        auto *pool = wl_shm_create_pool(shm_, fd, int(buffer->size));
        close(fd);
        Require(pool && buffer->pixels != MAP_FAILED, "Cannot map dialog buffer");
        buffer->native = wl_shm_pool_create_buffer(pool, 0, surface.width, surface.height,
                                                   surface.width * 4, WL_SHM_FORMAT_XRGB8888);
        wl_shm_pool_destroy(pool);
        Require(buffer->native, "Cannot create dialog buffer");
        std::fill_n(static_cast<std::uint32_t *>(buffer->pixels), buffer->size / 4,
                    0xff336699u + surface.index * 0x00330000u);
        xdg_surface_set_window_geometry(surface.xdg, 0, 0, surface.width, surface.height);
        wl_surface_attach(surface.native, buffer->native, 0, 0);
        wl_surface_damage_buffer(surface.native, 0, 0, surface.width, surface.height);
        wl_surface_commit(surface.native);
        buffers_.push_back(std::move(buffer));
    }

    void Create(unsigned index, xdg_toplevel *parent, bool modal)
    {
        auto &surface = surfaces_[index];
        surface.native = wl_compositor_create_surface(compositor_);
        surface.xdg = xdg_wm_base_get_xdg_surface(shell_, surface.native);
        surface.top = xdg_surface_get_toplevel(surface.xdg);
        static const xdg_surface_listener surface_listener{Configure};
        static const xdg_toplevel_listener top_listener{.configure = ToplevelConfigure,
                                                        .close = ToplevelClose};
        xdg_surface_add_listener(surface.xdg, &surface_listener, &surface);
        xdg_toplevel_add_listener(surface.top, &top_listener, &surface);
        xdg_toplevel_set_app_id(surface.top, "prism.dialog-wm-test");
        xdg_toplevel_set_title(surface.top, index == 0 ? "parent" : "child");
        if (parent) {
            xdg_toplevel_set_parent(surface.top, parent);
            surface.dialog = xdg_wm_dialog_v1_get_xdg_dialog(manager_, surface.top);
            if (modal) {
                xdg_dialog_v1_set_modal(surface.dialog);
            }
        }
        seen_.ids[index] = wl_proxy_get_id(reinterpret_cast<wl_proxy *>(surface.native));
        wl_surface_commit(surface.native);
    }

    void Destroy(Surface &surface)
    {
        if (surface.dialog) {
            xdg_dialog_v1_destroy(surface.dialog);
            surface.dialog = nullptr;
        }
        if (surface.top) {
            xdg_toplevel_destroy(surface.top);
            surface.top = nullptr;
        }
        if (surface.xdg) {
            xdg_surface_destroy(surface.xdg);
            surface.xdg = nullptr;
        }
        if (surface.native) {
            wl_surface_destroy(surface.native);
            surface.native = nullptr;
        }
    }

    void Process(Command command)
    {
        switch (command) {
        case Command::Dialog:
            Create(1, surfaces_[0].top, true);
            break;
        case Command::ExtraModal:
            Create(3, surfaces_[0].top, true);
            break;
        case Command::Nested:
            Create(3, surfaces_[1].top, true);
            break;
        case Command::Other:
            Create(2, nullptr, false);
            break;
        case Command::OtherDialog:
            Create(3, surfaces_[2].top, true);
            break;
        case Command::Barrier:
            Require(wl_display_roundtrip(display_) >= 0, "Client input barrier failed");
            ++seen_.barriers;
            break;
        case Command::ParentlessHint:
            Create(2, nullptr, false);
            surfaces_[2].dialog = xdg_wm_dialog_v1_get_xdg_dialog(manager_, surfaces_[2].top);
            xdg_dialog_v1_set_modal(surfaces_[2].dialog);
            break;
        case Command::CloseDialog:
            Destroy(surfaces_[1]);
            break;
        case Command::CloseParent:
            Destroy(surfaces_[0]);
            break;
        case Command::DestroyInertDialog: {
            auto *dialog = surfaces_[1].dialog;
            surfaces_[1].dialog = nullptr;
            Destroy(surfaces_[1]);
            xdg_dialog_v1_set_modal(dialog);
            xdg_dialog_v1_unset_modal(dialog);
            xdg_dialog_v1_destroy(dialog);
            break;
        }
        case Command::Duplicate: {
            auto *duplicate = xdg_wm_dialog_v1_get_xdg_dialog(manager_, surfaces_[1].top);
            wl_proxy_destroy(reinterpret_cast<wl_proxy *>(duplicate));
            break;
        }
        default:
            break;
        }
    }

    bool Pump()
    {
        while (wl_display_prepare_read(display_) != 0) {
            if (wl_display_dispatch_pending(display_) < 0) {
                return false;
            }
        }
        wl_display_flush(display_);
        pollfd fd{wl_display_get_fd(display_), POLLIN, 0};
        if (poll(&fd, 1, 5) <= 0) {
            wl_display_cancel_read(display_);
            return true;
        }
        return wl_display_read_events(display_) >= 0 && wl_display_dispatch_pending(display_) >= 0;
    }

    void Close()
    {
        for (auto it = surfaces_.rbegin(); it != surfaces_.rend(); ++it) {
            Destroy(*it);
        }
        buffers_.clear();
        if (manager_) {
            xdg_wm_dialog_v1_destroy(manager_);
        }
        if (shell_) {
            xdg_wm_base_destroy(shell_);
        }
        if (pointer_) {
            wl_pointer_destroy(pointer_);
        }
        if (keyboard_) {
            wl_keyboard_destroy(keyboard_);
        }
        if (seat_) {
            wl_seat_destroy(seat_);
        }
        if (shm_) {
            wl_shm_destroy(shm_);
        }
        if (compositor_) {
            wl_compositor_destroy(compositor_);
        }
        if (registry_) {
            wl_registry_destroy(registry_);
        }
        if (display_) {
            wl_display_flush(display_);
            wl_display_disconnect(display_);
        }
    }

    std::string socket_;
    Observations &seen_;
    wl_display *display_{};
    wl_registry *registry_{};
    wl_compositor *compositor_{};
    wl_shm *shm_{};
    wl_seat *seat_{};
    wl_pointer *pointer_{};
    wl_keyboard *keyboard_{};
    unsigned pointer_focus_{4}, keyboard_focus_{4};
    xdg_wm_base *shell_{};
    xdg_wm_dialog_v1 *manager_{};
    std::array<Surface, 4> surfaces_{};
    std::vector<std::unique_ptr<Buffer>> buffers_;
};

wlr_scene_surface *FindSurface(wlr_scene_node *node, unsigned id)
{
    if (node->type == WLR_SCENE_NODE_BUFFER) {
        auto *surface = wlr_scene_surface_try_from_buffer(wlr_scene_buffer_from_node(node));
        return surface && wl_resource_get_id(surface->surface->resource) == id ? surface : nullptr;
    }
    if (node->type == WLR_SCENE_NODE_TREE) {
        wlr_scene_node *child;
        wl_list_for_each(child, &wlr_scene_tree_from_node(node)->children, link)
        {
            if (auto *found = FindSurface(child, id)) {
                return found;
            }
        }
    }
    return nullptr;
}

struct Fixture {
    std::shared_ptr<wm::Compositor> compositor{std::make_shared<wm::Compositor>()};
    wm::WlrServer server{compositor};
    Observations seen;
    Client client{"wayland-prism-dialog-" + std::to_string(getpid()), seen};
    wlr_keyboard keyboard{};
    std::thread thread;

    Fixture()
    {
        Require(compositor->Initialize() &&
                    server.Initialize("wayland-prism-dialog-" + std::to_string(getpid())),
                "Cannot initialize dialog WM");
        server.Start();
        Require(server.InstallTheme(test::WmThemeFixture()).success, "Cannot install theme");
        static const wlr_keyboard_impl keyboard_impl{.name = "dialog-test-keyboard"};
        wlr_keyboard_init(&keyboard, &keyboard_impl, "dialog-test-keyboard");
        server.HandleNewInput(&keyboard.base);
        thread = std::thread(&Client::Run, &client);
    }

    ~Fixture()
    {
        seen.command = Command::Stop;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!seen.stopped && std::chrono::steady_clock::now() < deadline) {
            server.RunEventLoopIteration(5);
        }
        thread.join();
        server.Stop();
        wlr_keyboard_finish(&keyboard);
    }

    template <class Predicate> void Wait(Predicate predicate, const char *message)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!predicate() && !seen.failed && std::chrono::steady_clock::now() < deadline) {
            server.RunEventLoopIteration(5);
        }
        Require(!seen.failed && predicate(), message);
    }

    wlr_scene_surface *Surface(unsigned index)
    {
        const auto id = seen.ids[index].load();
        return id ? FindSurface(&server.GetScene()->tree.node, id) : nullptr;
    }

    bool Mapped(unsigned index)
    {
        auto *surface = Surface(index);
        int x{}, y{};
        return surface && surface->surface->mapped &&
               wlr_scene_node_coords(&surface->buffer->node, &x, &y);
    }

    contracts::LogicalRect Bounds(unsigned index)
    {
        auto *surface = Surface(index);
        int x{}, y{};
        Require(surface && wlr_scene_node_coords(&surface->buffer->node, &x, &y),
                "Missing mapped surface geometry");
        return {double(x), double(y), double(surface->surface->current.width),
                double(surface->surface->current.height)};
    }

    void Point(double x, double y)
    {
        server.HandleCursorMotion(200, x - server.GetCursor()->x, y - server.GetCursor()->y);
    }

    void Click(unsigned index)
    {
        const auto bounds = Bounds(index);
        Point(bounds.x + bounds.width / 2, bounds.y + bounds.height / 2);
        Require(server.GetSeat()->pointer_state.focused_surface == Surface(index)->surface,
                "Pointer focus did not select the visible target");
        server.HandleCursorButton(201, 272, WLR_BUTTON_PRESSED);
        server.HandleCursorButton(202, 272, WLR_BUTTON_RELEASED);
        Require(server.GetSeat()->keyboard_state.focused_surface == Surface(index)->surface,
                "Click did not activate the visible target");
    }

    void Barrier()
    {
        const auto expected = seen.barriers.load() + 1;
        seen.command = Command::Barrier;
        Wait([this, expected] { return seen.barriers == expected; },
             "Client did not acknowledge the input delivery barrier");
    }

    void Escape()
    {
        wlr_keyboard_key_event event{.time_msec = 203,
                                     .keycode = 1,
                                     .update_state = true,
                                     .state = WL_KEYBOARD_KEY_STATE_PRESSED};
        wlr_keyboard_notify_key(&keyboard, &event);
        event.state = WL_KEYBOARD_KEY_STATE_RELEASED;
        wlr_keyboard_notify_key(&keyboard, &event);
    }
};

void CheckSystemDragChord(Fixture &f)
{
    f.Click(0);
    const auto logo = xkb_keymap_mod_get_index(f.keyboard.keymap, XKB_MOD_NAME_LOGO);
    Require(logo != XKB_MOD_INVALID && logo < 32, "System drag fixture lacks its Logo modifier");
    wlr_keyboard_notify_modifiers(&f.keyboard, 1U << logo, 0, 0, 0);
    f.server.HandleCursorButton(204, 272, WLR_BUTTON_PRESSED);
    Require(!f.server.GetSeat()->pointer_state.button_count,
            "Logo primary Down did not start the system-owned drag");

    const auto parent = f.Bounds(2);
    f.Point(parent.x + 2, parent.y + 2);
    f.server.HandleCursorButton(205, 273, WLR_BUTTON_PRESSED);
    Require(f.server.GetSeat()->keyboard_state.focused_surface == f.Surface(0)->surface,
            "Blocked parent activation stole a system drag's second button");
    f.server.HandleCursorButton(206, 272, WLR_BUTTON_RELEASED);
    f.server.HandleCursorButton(207, 273, WLR_BUTTON_RELEASED);
    wlr_keyboard_notify_modifiers(&f.keyboard, 0, 0, 0, 0);
    f.Barrier();

    const auto before = f.seen.pointer_buttons[0].load();
    f.Click(0);
    f.Barrier();
    Require(f.seen.pointer_buttons[0] == before + 2 &&
                !f.server.GetSeat()->pointer_state.button_count,
            "System drag chord retained its drag or swallowed the next ordinary Up");
}

void CheckBlockedParentActivation()
{
    Fixture f;
    f.Wait([&f] { return f.seen.ready && f.Mapped(0); }, "First parent did not map");
    f.seen.command = Command::Dialog;
    f.Wait([&f] { return f.Mapped(1); }, "First modal did not map");
    f.seen.command = Command::Other;
    f.Wait([&f] { return f.Mapped(2); }, "Second parent did not map");
    f.seen.command = Command::OtherDialog;
    f.Wait([&f] { return f.Mapped(3); }, "Second modal did not map");
    f.Click(1);
    f.Barrier();
    const auto parent = f.Bounds(2);
    f.server.HandleCursorButton(200, 272, WLR_BUTTON_PRESSED);
    f.Point(parent.x + 2, parent.y + 2);
    f.server.HandleCursorButton(201, 273, WLR_BUTTON_PRESSED);
    Require(f.server.GetSeat()->keyboard_state.focused_surface == f.Surface(1)->surface &&
                f.server.GetSeat()->pointer_state.focused_surface == f.Surface(1)->surface &&
                f.server.GetSeat()->pointer_state.button_count == 2,
            "Blocked parent activation stole an existing client pointer chord");
    f.server.HandleCursorButton(202, 273, WLR_BUTTON_RELEASED);
    f.server.HandleCursorButton(203, 272, WLR_BUTTON_RELEASED);
    f.Barrier();
    const auto first_buttons = f.seen.pointer_buttons[1].load();
    const auto parent_buttons = f.seen.pointer_buttons[2].load();
    const auto dialog_buttons = f.seen.pointer_buttons[3].load();
    const auto parent_keys = f.seen.keyboard_keys[2].load();
    const auto dialog_keys = f.seen.keyboard_keys[3].load();

    f.Point(parent.x + 2, parent.y + 2);
    Require(!f.server.GetSeat()->pointer_state.focused_surface,
            "Blocked parent acquired pointer focus");
    f.server.HandleCursorButton(201, 272, WLR_BUTTON_PRESSED);
    Require(f.server.GetSeat()->keyboard_state.focused_surface == f.Surface(3)->surface &&
                f.server.GetSeat()->keyboard_state.focused_surface != f.Surface(2)->surface,
            "Blocked parent press did not activate its own modal surface");
    Require(!f.server.GetSeat()->pointer_state.focused_surface &&
                !f.server.GetSeat()->pointer_state.button_count,
            "Blocked press entered the client pointer sequence");
    const auto first = f.Bounds(1);
    f.Point(first.x + first.width / 2, first.y + first.height / 2);
    f.server.HandleCursorButton(202, 272, WLR_BUTTON_RELEASED);
    f.Barrier();
    Require(f.seen.pointer_buttons[1] == first_buttons &&
                f.seen.pointer_buttons[2] == parent_buttons &&
                f.seen.pointer_buttons[3] == dialog_buttons &&
                !f.server.GetSeat()->pointer_state.button_count,
            "Consumed modal activation leaked a Down or Up to a client");

    f.Escape();
    f.Barrier();
    Require(f.seen.keyboard_keys[3] == dialog_keys + 1 && f.seen.keyboard_keys[2] == parent_keys,
            "Escape did not reach the activated modal keyboard surface");
    f.seen.command = Command::CloseDialog;
    f.Wait([&f] { return !f.Surface(1); }, "First modal teardown failed");
    const auto ordinary_buttons = f.seen.pointer_buttons[0].load();
    f.Click(0);
    f.Barrier();
    Require(f.seen.pointer_buttons[0] == ordinary_buttons + 2,
            "Consumed modal chord blocked another application's ordinary click");
    CheckSystemDragChord(f);
}

void CheckModalAndLifecycle()
{
    Fixture f;
    f.Wait([&f] { return f.seen.ready && f.Mapped(0); }, "Parent did not map");
    const auto parent = f.compositor->GetWindows().front()->GetBounds();
    f.seen.command = Command::Dialog;
    f.Wait([&f] { return f.Mapped(1); }, "Modal did not map");
    Require(f.compositor->GetWindows().size() == 1 &&
                f.compositor->GetWindows().front()->GetBounds() == parent,
            "Dialog changed its parent's BSP tile");
    const auto dialog = f.Bounds(1);
    Require(dialog.width == 300 && dialog.height == 180, "WM forced a dialog content resize");
    f.Point(parent.x + 2, parent.y + 2);
    Require(!f.server.GetSeat()->pointer_state.focused_surface,
            "Modal parent still received pointer focus");
    f.Click(1);

    f.seen.command = Command::ExtraModal;
    f.Wait([&f] { return f.seen.closed[3] > 0; }, "Second modal was not rejected");
    Require(!f.Mapped(3) && f.compositor->GetWindows().size() == 1,
            "Rejected modal became a BSP window");
    f.seen.command = Command::Other;
    f.Wait([&f] { return f.Mapped(2); }, "Other application did not map");
    Require(f.compositor->GetWindows().size() == 2, "Other application was not managed");
    f.Click(2);
    f.Click(1);
    f.seen.command = Command::CloseDialog;
    f.Wait([&f] { return !f.Surface(1); }, "Dialog teardown leaked a scene surface");
    f.Click(0);
    f.seen.command = Command::Dialog;
    f.Wait([&f] { return f.Mapped(1); }, "Dialog could not reopen");
    f.seen.command = Command::CloseParent;
    f.Wait([&f] { return f.seen.closed[1] > 0 && !f.Mapped(1); },
           "Destroying parent left an interactive dialog");
    Require(f.compositor->GetWindows().size() == 1, "Parent destruction promoted its dialog");
}

void CheckDuplicateObject()
{
    Fixture f;
    f.Wait([&f] { return f.seen.ready && f.Mapped(0); }, "Parent did not map");
    f.seen.command = Command::Dialog;
    f.Wait([&f] { return f.Mapped(1); }, "Duplicate-object fixture did not map");
    f.seen.command = Command::Duplicate;
    f.Wait([&f] { return f.seen.protocol_error != 0; }, "Duplicate dialog object was accepted");
    Require(f.seen.protocol_error == XDG_WM_DIALOG_V1_ERROR_ALREADY_USED + 1,
            "Duplicate dialog returned the wrong standard protocol error");
}

void CheckParentlessAndInertObjects()
{
    Fixture f;
    f.Wait([&f] { return f.seen.ready && f.Mapped(0); }, "Parent did not map");
    f.seen.command = Command::ParentlessHint;
    f.Wait([&f] { return f.Mapped(2); }, "Parentless dialog hint did not map as a normal window");
    Require(f.compositor->GetWindows().size() == 2,
            "Parentless dialog hint bypassed normal BSP management");
    f.Click(0);
    f.seen.command = Command::Dialog;
    f.Wait([&f] { return f.Mapped(1); }, "Inert-object fixture did not map");
    f.seen.command = Command::Nested;
    f.Wait([&f] { return f.seen.closed[3] > 0; }, "Nested dialog was not rejected");
    Require(!f.Mapped(3) && f.compositor->GetWindows().size() == 2,
            "Rejected nested dialog became a BSP window");
    f.seen.command = Command::DestroyInertDialog;
    f.Wait([&f] { return !f.Surface(1); }, "Inert dialog object retained its native window");
    f.Click(0);
}
} // namespace

int main()
{
    char runtime_template[] = "/tmp/prism-dialog-wm.XXXXXX";
    char *runtime = mkdtemp(runtime_template);
    if (!runtime) {
        return 1;
    }
    setenv("XDG_RUNTIME_DIR", runtime, 1);
    setenv("WLR_BACKENDS", "headless", 1);
    setenv("WLR_RENDERER", "pixman", 1);
    try {
        CheckBlockedParentActivation();
        CheckModalAndLifecycle();
        CheckDuplicateObject();
        CheckParentlessAndInertObjects();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "dialog WM gate: %s\n", error.what());
        std::filesystem::remove_all(runtime);
        return 1;
    }
    std::filesystem::remove_all(runtime);
    std::puts("Standard dialog BSP isolation, modal focus and object lifecycle passed");
}
