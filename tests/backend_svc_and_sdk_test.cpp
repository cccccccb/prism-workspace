#include "daemon_server.hpp"
#include "test_support.hpp"

#include "prism/app/backend_sdk.hpp"
#include "prism/svc/contracts.hpp"
#include "prism/svc/transport.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>

namespace {

using namespace prism::svc;
using namespace prism::app;

struct TestHostHarness {
    ServiceClientConnection conn;
    ServiceClient *sdk_client{nullptr};
    int batch_begins{0};
    int batch_commits{0};
    PrismHostApiV1 api{};

    TestHostHarness()
    {
        api.struct_size = sizeof(api);
        api.abi_version = PRISM_APP_ABI_V1;
        api.context = this;
        api.begin_state_batch = &BeginBatch;
        api.commit_state_batch = &CommitBatch;
        api.invoke_service = &Invoke;
        api.cancel_service_call = &Cancel;
        api.subscribe_service = &Subscribe;
        api.unsubscribe_service = &Unsubscribe;
    }

    static int32_t BeginBatch(void *ctx) noexcept
    {
        ++static_cast<TestHostHarness *>(ctx)->batch_begins;
        return 0;
    }

    static int32_t CommitBatch(void *ctx) noexcept
    {
        ++static_cast<TestHostHarness *>(ctx)->batch_commits;
        return 0;
    }

    static uint64_t Invoke(void *ctx, const PrismServiceCallV1 *call) noexcept
    {
        auto *self = static_cast<TestHostHarness *>(ctx);
        const std::span<const std::uint8_t> payload(call->payload.data, call->payload.size);
        return self->conn.SendCall(static_cast<ServiceId>(call->service_id), call->method_id,
                                   payload, static_cast<std::uint8_t>(call->flags),
                                   call->attached_fd);
    }

    static int32_t Cancel(void *ctx, uint64_t req_id) noexcept
    {
        return static_cast<TestHostHarness *>(ctx)->conn.SendCancel(req_id) ? 0 : -1;
    }

    static uint64_t Subscribe(void *ctx, uint32_t svc_id, uint32_t topic_id,
                              PrismServiceBytesV1 filter) noexcept
    {
        auto *self = static_cast<TestHostHarness *>(ctx);
        const std::span<const std::uint8_t> bytes(filter.data, filter.size);
        return self->conn.SendSubscribe(static_cast<ServiceId>(svc_id), topic_id, bytes,
                                        static_cast<std::uint8_t>(FrameFlags::JsonDto));
    }

    static int32_t Unsubscribe(void *ctx, uint64_t sub_id) noexcept
    {
        return static_cast<TestHostHarness *>(ctx)->conn.SendUnsubscribe(sub_id) ? 0 : -1;
    }

    void Attach(ServiceClient *client)
    {
        sdk_client = client;
        conn.SetHandlers(
            [this](const Frame &f) {
                PrismServiceReplyV1 r{};
                r.struct_size = sizeof(r);
                r.request_id = f.header.req_id;
                r.status_code = f.header.status_code;
                r.flags = f.header.flags;
                r.payload = {f.payload.data(), f.payload.size()};
                r.attached_fd = f.attached_fd;
                if (sdk_client) {
                    sdk_client->OnServiceReply(r);
                }
            },
            [this](const Frame &f) {
                PrismServiceEventV1 e{};
                e.struct_size = sizeof(e);
                e.subscription_id = f.header.req_id;
                e.service_id = f.header.service_id;
                e.topic_id = f.header.method_id;
                e.flags = f.header.flags;
                e.payload = {f.payload.data(), f.payload.size()};
                e.attached_fd = f.attached_fd;
                if (sdk_client) {
                    sdk_client->OnServiceEvent(e);
                }
            });
    }

    template <typename Pred> void PumpUntil(Pred &&pred)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!pred() && std::chrono::steady_clock::now() < deadline) {
            conn.Pump(10);
        }
        PRISM_CHECK(pred());
    }
};

} // namespace

int main()
{
    const std::filesystem::path ws_root(PRISM_WORKSPACE_ROOT);
    const std::filesystem::path tmp_root =
        std::filesystem::temp_directory_path() / ("prism_svc_ctest_" + std::to_string(::getpid()));
    std::error_code ec;
    std::filesystem::remove_all(tmp_root, ec);

    DaemonConfig cfg;
    cfg.socket_path = tmp_root / "prismd.sock";
    cfg.data_dir = tmp_root / "data";
    cfg.app_roots = {ws_root / "demos"};
    cfg.worker_threads = 2;

    PrismDaemon daemon(cfg);
    daemon.RegisterDefaultPhaseAModules();
    PRISM_CHECK(daemon.Start());

    std::thread daemon_thread([&daemon]() { daemon.Run(); });

    TestHostHarness host;
    PRISM_CHECK(host.conn.Connect(cfg.socket_path));
    ServiceClient client(&host.api);
    host.Attach(&client);

    // 1. Register context + check Broker discovery (5 Phase A + 3 Stage 2.5 stubs).
    bool reg_ok = false;
    auto g_reg = client.Call<BrokerRegisterContextRequestDto, BrokerRegisterContextReplyDto>(
        ServiceId::Broker, static_cast<std::uint32_t>(BrokerMethod::RegisterClientContext),
        {"prism_notepad",
         {PRISM_SVC_CAP_BROKER_INSPECT, PRISM_SVC_CAP_SETTINGS_READ, PRISM_SVC_CAP_SETTINGS_WRITE,
          PRISM_SVC_CAP_FS_READ, PRISM_SVC_CAP_FS_WRITE, PRISM_SVC_CAP_SYSTEM_INFO,
          PRISM_SVC_CAP_APPS_READ, PRISM_SVC_CAP_MEDIA_PLAYBACK},
         false},
        [&](ServiceResult<BrokerRegisterContextReplyDto> r) {
            PRISM_CHECK(r.Ok() && r.value.accepted);
            reg_ok = true;
        });
    host.PumpUntil([&]() { return reg_ok; });

    BrokerClient broker(client);
    bool list_ok = false;
    auto g_list = broker.ListServices([&](ServiceResult<BrokerListServicesReplyDto> r) {
        PRISM_CHECK(r.Ok() && r.value.services.size() == 8);
        list_ok = true;
    });
    host.PumpUntil([&]() { return list_ok; });

    // 2. Settings SQLite WAL + live subscription + cross-app domain isolation.
    SettingsClient settings(client);
    bool event_seen = false;
    auto sub = settings.SubscribeChanged("app.prism_notepad.",
                                         [&](const SettingsChangedEventDto &ev, int) {
                                             PRISM_CHECK(ev.key == "app.prism_notepad.font_size");
                                             PRISM_CHECK(ev.value_json == "16");
                                             event_seen = true;
                                         });

    bool set_ok = false;
    auto g_set = settings.Set("app.prism_notepad.font_size", "16",
                              [&](ServiceResult<SettingsGetReplyDto> r) {
                                  PRISM_CHECK(r.Ok() && r.value.found);
                                  set_ok = true;
                              });
    host.PumpUntil([&]() { return set_ok && event_seen; });

    bool cross_denied = false;
    auto g_cross =
        settings.Set("app.other_app.secret", "1", [&](ServiceResult<SettingsGetReplyDto> r) {
            PRISM_CHECK(r.status == Status::PermissionDenied);
            cross_denied = true;
        });
    host.PumpUntil([&]() { return cross_denied; });

    // 3. Sandboxed FS: traversal denied, WriteAtomic + ReadText + SCM_RIGHTS OpenFd succeed.
    FsClient fs(client);
    bool trav_denied = false;
    auto g_trav = fs.ReadText("../escape.txt", [&](ServiceResult<FsReadTextReplyDto> r) {
        PRISM_CHECK(r.status == Status::PermissionDenied);
        trav_denied = true;
    });
    host.PumpUntil([&]() { return trav_denied; });

    bool write_ok = false;
    auto g_wr = fs.WriteAtomic("doc.txt", "Prism WAL + Sandbox",
                               [&](ServiceResult<FsWriteAtomicReplyDto> r) {
                                   PRISM_CHECK(r.Ok() && r.value.bytes_written == 19);
                                   write_ok = true;
                               });
    host.PumpUntil([&]() { return write_ok; });

    bool fd_ok = false;
    auto g_fd = fs.OpenFd("doc.txt", false, [&](ServiceResult<FsOpenFdReplyDto> r) {
        PRISM_CHECK(r.Ok() && r.attached_fd >= 0);
        char buf[64]{};
        const ssize_t n = ::read(r.attached_fd, buf, sizeof(buf) - 1);
        PRISM_CHECK(n == 19 &&
                    std::string_view(buf, static_cast<std::size_t>(n)) == "Prism WAL + Sandbox");
        fd_ok = true;
    });
    host.PumpUntil([&]() { return fd_ok; });

    // 4. System + Apps catalog + Frozen Stage 2.5 stub.
    SystemClient sys(client);
    bool sys_ok = false;
    auto g_sys = sys.GetInfo([&](ServiceResult<SystemInfoReplyDto> r) {
        PRISM_CHECK(r.Ok() && r.value.cpu_cores >= 1);
        sys_ok = true;
    });
    host.PumpUntil([&]() { return sys_ok; });

    AppsClient apps(client);
    bool apps_ok = false;
    auto g_apps = apps.ListInstalled([&](ServiceResult<AppsListInstalledReplyDto> r) {
        PRISM_CHECK(r.Ok() && r.value.apps.size() == 2);
        apps_ok = true;
    });
    host.PumpUntil([&]() { return apps_ok; });

    MediaClient media(client);
    bool media_stub = false;
    auto g_media =
        media.Open({"file:///test.mp4", false, true}, [&](ServiceResult<MediaPlaybackStateDto> r) {
            PRISM_CHECK(r.status == Status::Unavailable);
            media_stub = true;
        });
    host.PumpUntil([&]() { return media_stub; });

    sub.Unsubscribe();
    host.conn.Disconnect();
    daemon.Stop();
    daemon_thread.join();
    std::filesystem::remove_all(tmp_root, ec);

    std::cout << "prism_backend_svc_test: prismd + SQLite WAL + Broker + FS SCM_RIGHTS verified\n";
    return 0;
}
