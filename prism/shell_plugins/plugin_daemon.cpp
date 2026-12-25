#include "plugin_daemon.hpp"

#include "prism/protocols/apps.hpp"
#include "prism/protocols/settings.hpp"

#include <cerrno>
#include <chrono>
#include <functional>
#include <iostream>
#include <poll.h>
#include <unistd.h>
#include <utility>

namespace prism::shell_plugins {

namespace {

constexpr std::uint64_t kTickDispatchIntervalMs = 1000U;

std::uint64_t NowMonotonicMs() noexcept
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

} // namespace

PluginDaemon::PluginDaemon(PluginDaemonConfig config,
                           std::vector<std::unique_ptr<IShellPlugin>> plugins)
    : config_(std::move(config)), plugins_(std::move(plugins))
{
}

PluginDaemon::~PluginDaemon()
{
    Stop();
    client_.Disconnect();
}

void PluginDaemon::Stop() noexcept
{
    running_.store(false);
}

void PluginDaemon::RegisterShellItem(const proto::shell::ShellItem &item)
{
    SendShellRegister(item);
}

void PluginDaemon::UpdateShellItem(const proto::shell::ShellItem &item)
{
    SendShellUpdate(item);
}

void PluginDaemon::UpdateShellPanel(const proto::shell::ShellPanel &panel)
{
    SendShellPanel(panel);
}

void PluginDaemon::RegisterShortcut(const proto::shortcuts::ShortcutSpec &spec)
{
    if (!client_.Connected()) {
        return;
    }
    proto::shortcuts::Register req;
    req.items.push_back(spec);
    (void)client_.SendCall(proto::shortcuts::kServiceId,
                           static_cast<std::uint32_t>(proto::shortcuts::Method::Register),
                           proto::EncodeDto(req),
                           static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

std::uint64_t PluginDaemon::CallService(svc::ServiceId service_id, std::uint32_t method_id,
                                        const std::vector<std::uint8_t> &payload)
{
    if (!client_.Connected()) {
        return 0U;
    }
    const std::uint64_t req_id = client_.SendCall(
        service_id, method_id, payload, static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
    return req_id;
}

void PluginDaemon::WriteSystemSetting(std::string_view key, std::string_view value_json)
{
    if (!client_.Connected() || key.empty()) {
        return;
    }
    proto::settings::Set req;
    req.key.assign(key);
    req.value_json.assign(value_json);
    (void)client_.SendCall(
        proto::settings::kServiceId, static_cast<std::uint32_t>(proto::settings::Method::Set),
        proto::EncodeDto(req), static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

void PluginDaemon::LaunchInstalledApp(std::string_view app_id)
{
    if (!client_.Connected() || app_id.empty()) {
        return;
    }
    proto::apps::Launch req;
    req.app_id.assign(app_id);
    (void)client_.SendCall(
        proto::apps::kServiceId, static_cast<std::uint32_t>(proto::apps::Method::Launch),
        proto::EncodeDto(req), static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

void PluginDaemon::EmitSignal(PluginSignal signal)
{
    for (auto &plugin : plugins_) {
        plugin->OnSignal(*this, signal);
    }
}

bool PluginDaemon::ConnectAndRegister()
{
    actions_sub_id_ = 0U;
    settings_sub_id_ = 0U;
    shortcuts_sub_id_ = 0U;

    client_.SetHandlers(std::bind_front(&PluginDaemon::OnServiceReply, this),
                        std::bind_front(&PluginDaemon::OnServiceEvent, this));

    if (!client_.Connect(config_.prismd_socket)) {
        return false;
    }

    actions_sub_id_ = client_.SendSubscribe(
        proto::shell::kServiceId, static_cast<std::uint32_t>(proto::shell::Topic::ActionEvents),
        proto::EncodeDto(proto::shell::WatchActions{}),
        static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    proto::settings::WatchChanged watch_settings;
    watch_settings.prefix = "system.";
    settings_sub_id_ = client_.SendSubscribe(
        proto::settings::kServiceId, static_cast<std::uint32_t>(proto::settings::Topic::Changed),
        proto::EncodeDto(watch_settings), static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    shortcuts_sub_id_ =
        client_.SendSubscribe(proto::shortcuts::kServiceId,
                              static_cast<std::uint32_t>(proto::shortcuts::Topic::TriggeredEvents),
                              proto::EncodeDto(proto::shortcuts::WatchTriggered{}),
                              static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));

    for (auto &plugin : plugins_) {
        plugin->OnConnect(*this);
    }

    return client_.Flush();
}

void PluginDaemon::OnServiceReply(const svc::Frame &frame)
{
    for (auto &plugin : plugins_) {
        if (plugin->OnServiceReply(*this, frame)) {
            return;
        }
    }

    if (frame.header.status_code != static_cast<std::uint32_t>(svc::Status::Ok)) {
        std::cerr << "prism-shell-plugins: service call failed (service=" << frame.header.service_id
                  << ", method=" << frame.header.method_id
                  << ", status=" << frame.header.status_code << ")\n";
    }
}

void PluginDaemon::OnServiceEvent(const svc::Frame &frame)
{
    if (actions_sub_id_ != 0U && frame.header.req_id == actions_sub_id_) {
        proto::shell::ActionEvent ev;
        if (proto::DecodeDto(frame.payload, ev)) {
            DispatchShellAction(ev);
        }
        return;
    }

    if (settings_sub_id_ != 0U && frame.header.req_id == settings_sub_id_) {
        proto::settings::ChangedEvent ev;
        if (proto::DecodeDto(frame.payload, ev)) {
            for (auto &plugin : plugins_) {
                plugin->OnSettingChanged(*this, ev.key, ev.value_json);
            }
        }
        return;
    }

    if (shortcuts_sub_id_ != 0U && frame.header.req_id == shortcuts_sub_id_) {
        proto::shortcuts::TriggeredEvent ev;
        if (proto::DecodeDto(frame.payload, ev)) {
            for (auto &plugin : plugins_) {
                if (plugin->OnShortcut(*this, ev)) {
                    return;
                }
            }
        }
    }
}

void PluginDaemon::DispatchShellAction(const proto::shell::ActionEvent &ev)
{
    for (auto &plugin : plugins_) {
        if (plugin->OnAction(*this, ev)) {
            return;
        }
    }
}

void PluginDaemon::SendShellRegister(const proto::shell::ShellItem &item)
{
    if (!client_.Connected()) {
        return;
    }
    const auto bytes = proto::EncodeDto(proto::shell::RegisterItem{item});
    (void)client_.SendCall(proto::shell::kServiceId,
                           static_cast<std::uint32_t>(proto::shell::Method::RegisterItem), bytes,
                           static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

void PluginDaemon::SendShellUpdate(const proto::shell::ShellItem &item)
{
    if (!client_.Connected()) {
        return;
    }
    const auto bytes = proto::EncodeDto(proto::shell::UpdateItem{item});
    (void)client_.SendCall(proto::shell::kServiceId,
                           static_cast<std::uint32_t>(proto::shell::Method::UpdateItem), bytes,
                           static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

void PluginDaemon::SendShellPanel(const proto::shell::ShellPanel &panel)
{
    if (!client_.Connected()) {
        return;
    }
    const auto bytes = proto::EncodeDto(proto::shell::UpdatePanel{panel});
    (void)client_.SendCall(proto::shell::kServiceId,
                           static_cast<std::uint32_t>(proto::shell::Method::UpdatePanel), bytes,
                           static_cast<std::uint8_t>(svc::FrameFlags::JsonDto));
    (void)client_.Flush();
}

int PluginDaemon::Run()
{
    running_.store(true);
    std::uint64_t last_tick_ms = 0U;

    while (running_.load()) {
        if (!client_.Connected()) {
            if (!ConnectAndRegister()) {
                ::usleep(200000);
                continue;
            }
            last_tick_ms = NowMonotonicMs();
        }

        pollfd pfd{};
        pfd.fd = client_.Fd();
        pfd.events = static_cast<short>(POLLIN | (client_.HasPendingWrite() ? POLLOUT : 0));
        const int ready = ::poll(&pfd, 1, 500);
        if (ready < 0 && errno != EINTR) {
            break;
        }

        if (client_.Connected() && !client_.Pump(0)) {
            client_.Disconnect();
            continue;
        }

        const std::uint64_t now = NowMonotonicMs();
        if (now >= last_tick_ms + kTickDispatchIntervalMs) {
            last_tick_ms = now;
            for (auto &plugin : plugins_) {
                plugin->OnTick(*this, now);
            }
        }
    }

    client_.Disconnect();
    return 0;
}

} // namespace prism::shell_plugins
