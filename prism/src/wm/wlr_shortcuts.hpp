#pragma once

#include "prism/protocols/shortcuts.hpp"
#include "prism/svc/transport.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>

struct wl_event_loop;
struct wl_event_source;

namespace prism::wm {

struct MatchedShortcut {
    std::uint64_t binding_id{0};
    proto::shortcuts::RouteKind route_kind{proto::shortcuts::RouteKind::DaemonDispatch};
    proto::shortcuts::WmActionKind wm_action{proto::shortcuts::WmActionKind::None};
    std::int32_t wm_arg{0};
};

class WlrShortcuts {
public:
    WlrShortcuts() = default;
    ~WlrShortcuts();

    WlrShortcuts(const WlrShortcuts &) = delete;
    WlrShortcuts &operator=(const WlrShortcuts &) = delete;

    void Initialize(wl_event_loop *loop);
    void Shutdown();

    std::optional<MatchedShortcut> Match(proto::shortcuts::ShortcutContext context,
                                         std::uint32_t wlr_modifiers, std::uint32_t keysym,
                                         proto::shortcuts::TriggerMode trigger) const noexcept;

    void ReportTriggered(std::uint64_t binding_id, std::uint32_t serial,
                         std::uint64_t timestamp_ns);

private:
    struct LookupKey {
        std::uint8_t context{0};
        std::uint8_t trigger{0};
        std::uint32_t modifiers{0};
        std::uint32_t keysym{0};

        bool operator==(const LookupKey &) const noexcept = default;
    };

    struct LookupKeyHash {
        std::size_t operator()(const LookupKey &k) const noexcept;
    };

    static int OnFdEvent(int fd, std::uint32_t mask, void *data);
    static int OnReconnectTimer(void *data);

    void LoadBuiltinFallback();
    void ApplyTable(const proto::shortcuts::CompiledTableSnapshot &snapshot);
    void TryConnect();
    void HandleDisconnect();
    void ScheduleReconnect();
    void UpdateFdInterest();
    void SendFrame(const prism::svc::Frame &frame);
    void SendInitialRegistration();
    void HandleIncomingFrame(const prism::svc::Frame &frame);

    wl_event_loop *loop_{nullptr};
    std::unique_ptr<prism::svc::UdsConnection> conn_;
    wl_event_source *fd_source_{nullptr};
    wl_event_source *reconnect_timer_{nullptr};

    std::uint64_t next_req_id_{1};
    std::uint64_t table_sub_id_{0};
    std::uint64_t table_revision_{0};
    std::unordered_map<LookupKey, MatchedShortcut, LookupKeyHash> table_;
};

} // namespace prism::wm
