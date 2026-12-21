#include "prism/protocols/settings.hpp"
#include "prism/svc/service_module.hpp"

#include "sqlite_store_p.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::svc {

namespace {

static std::uint64_t NowEpochMs() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

static bool HasPeerCapability(const PeerIdentity &peer, std::string_view cap) noexcept
{
    if (peer.privileged) {
        return true;
    }

    for (const auto &owned : peer.capabilities) {
        if (owned == cap) {
            return true;
        }
    }

    return false;
}

static bool ValidSettingsKey(std::string_view key) noexcept
{
    if (key.empty() || key.size() > 256) {
        return false;
    }

    for (const char ch : key) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
        if (!ok) {
            return false;
        }
    }

    return true;
}

static bool CanAccessKey(const PeerIdentity &peer, std::string_view key, bool write)
{
    if (peer.privileged) {
        return true;
    }

    if (key.starts_with(PRISM_SVC_DOMAIN_SYSTEM_PREFIX)) {
        if (!write) {
            return true;
        }
        return HasPeerCapability(peer, PRISM_SVC_CAP_SYSTEM_SETTINGS_WRITE);
    }

    if (key.starts_with(PRISM_SVC_DOMAIN_APP_PREFIX)) {
        if (peer.app_id.empty()) {
            return false;
        }
        const std::string own_prefix = std::string(PRISM_SVC_DOMAIN_APP_PREFIX) + peer.app_id + ".";
        return key.starts_with(own_prefix);
    }

    return false;
}

constexpr std::array<MethodDescriptor, 5> kSettingsMethods = {{
    {static_cast<std::uint32_t>(proto::settings::Method::Get), "settings.get",
     PRISM_SVC_CAP_SETTINGS_READ, RiskLevel::Low, CallMode::Unary, "{\"key\":\"string\"}",
     "{\"found\":\"bool\",\"entry\":{\"key\":\"string\",\"value_json\":\"string\"}}",
     "Read a setting value from system.* or own app.<id>.* domain"},
    {static_cast<std::uint32_t>(proto::settings::Method::Set), "settings.set",
     PRISM_SVC_CAP_SETTINGS_WRITE, RiskLevel::Low, CallMode::Unary,
     "{\"key\":\"string\",\"value_json\":\"string\"}", "{\"found\":\"bool\",\"entry\":{}}",
     "Atomically persist a setting value in SQLite WAL store"},
    {static_cast<std::uint32_t>(proto::settings::Method::Remove), "settings.remove",
     PRISM_SVC_CAP_SETTINGS_WRITE, RiskLevel::Low, CallMode::Unary, "{\"key\":\"string\"}",
     "{\"found\":\"bool\"}", "Delete a setting key from SQLite WAL store"},
    {static_cast<std::uint32_t>(proto::settings::Method::ListPrefix), "settings.list_prefix",
     PRISM_SVC_CAP_SETTINGS_READ, RiskLevel::Low, CallMode::Unary,
     "{\"prefix\":\"string\",\"limit\":\"uint32\"}", "{\"entries\":[]}",
     "List settings matching a domain prefix"},
    {static_cast<std::uint32_t>(proto::settings::Topic::Changed), "settings.changed",
     PRISM_SVC_CAP_SETTINGS_READ, RiskLevel::Low, CallMode::EventTopic, "{\"prefix\":\"string\"}",
     "{\"key\":\"string\",\"value_json\":\"string\",\"removed\":\"bool\"}",
     "Subscribe to setting changes matching a prefix"},
}};

class SettingsService;

struct GetTaskState {
    SqliteDatabase *db{nullptr};
    std::mutex *mutex{nullptr};
    ServiceResponder *responder{nullptr};
    ClientId client_id{0};
    std::uint64_t req_id{0};
    std::string key;
    proto::settings::GetReply reply;
    bool ok{false};
};

struct GetWorkRunner {
    std::shared_ptr<GetTaskState> state;

    void operator()() const
    {
        std::lock_guard<std::mutex> lock(*state->mutex);
        auto stmt = state->db->Prepare(
            "SELECT domain_key, value_json, updated_ms FROM kv_entries WHERE domain_key=?1;");
        if (!stmt || !stmt.BindText(1, state->key)) {
            return;
        }

        const int rc = stmt.Step();
        if (rc == 1) {
            state->reply.found = true;
            state->reply.entry.key = stmt.ColumnText(0);
            state->reply.entry.value_json = stmt.ColumnText(1);
            state->reply.entry.updated_ms = static_cast<std::uint64_t>(stmt.ColumnInt64(2));
            state->ok = true;
        } else if (rc == 0) {
            state->reply.found = false;
            state->ok = true;
        }
    }
};

struct GetWorkCompletion {
    std::shared_ptr<GetTaskState> state;

    void operator()() const
    {
        if (!state->ok) {
            const proto::ErrorDetail err{"SQLite read failed"};
            state->responder->Reply(state->client_id, state->req_id, proto::settings::kServiceId,
                                    static_cast<std::uint32_t>(proto::settings::Method::Get),
                                    Status::InternalError, proto::EncodeDto(err));
            return;
        }

        state->responder->Reply(state->client_id, state->req_id, proto::settings::kServiceId,
                                static_cast<std::uint32_t>(proto::settings::Method::Get),
                                Status::Ok, proto::EncodeDto(state->reply));
    }
};

struct SetTaskState {
    SettingsService *service{nullptr};
    SqliteDatabase *db{nullptr};
    std::mutex *mutex{nullptr};
    ServiceResponder *responder{nullptr};
    ClientId client_id{0};
    std::uint64_t req_id{0};
    std::string key;
    std::string value_json;
    std::uint64_t now_ms{0};
    bool ok{false};
};

struct SetWorkRunner {
    std::shared_ptr<SetTaskState> state;

    void operator()() const
    {
        std::lock_guard<std::mutex> lock(*state->mutex);
        auto stmt = state->db->Prepare(
            "INSERT INTO kv_entries(domain_key, value_json, updated_ms) VALUES(?1, ?2, ?3) "
            "ON CONFLICT(domain_key) DO UPDATE SET value_json=excluded.value_json, "
            "updated_ms=excluded.updated_ms;");
        if (!stmt || !stmt.BindText(1, state->key) || !stmt.BindText(2, state->value_json) ||
            !stmt.BindInt64(3, static_cast<std::int64_t>(state->now_ms))) {
            return;
        }
        state->ok = (stmt.Step() == 0);
    }
};

struct RemoveTaskState {
    SettingsService *service{nullptr};
    SqliteDatabase *db{nullptr};
    std::mutex *mutex{nullptr};
    ServiceResponder *responder{nullptr};
    ClientId client_id{0};
    std::uint64_t req_id{0};
    std::string key;
    std::uint64_t now_ms{0};
    bool removed{false};
    bool ok{false};
};

struct RemoveWorkRunner {
    std::shared_ptr<RemoveTaskState> state;

    void operator()() const
    {
        std::lock_guard<std::mutex> lock(*state->mutex);
        auto stmt = state->db->Prepare("DELETE FROM kv_entries WHERE domain_key=?1;");
        if (!stmt || !stmt.BindText(1, state->key)) {
            return;
        }

        if (stmt.Step() == 0) {
            state->removed = state->db->Changes() > 0;
            state->ok = true;
        }
    }
};

struct ListTaskState {
    SqliteDatabase *db{nullptr};
    std::mutex *mutex{nullptr};
    ServiceResponder *responder{nullptr};
    ClientId client_id{0};
    std::uint64_t req_id{0};
    std::string prefix;
    std::uint32_t limit{128};
    proto::settings::ListReply reply;
    bool ok{false};
};

struct ListWorkRunner {
    std::shared_ptr<ListTaskState> state;

    void operator()() const
    {
        std::lock_guard<std::mutex> lock(*state->mutex);
        auto stmt = state->db->Prepare(
            "SELECT domain_key, value_json, updated_ms FROM kv_entries "
            "WHERE domain_key >= ?1 AND domain_key < ?2 ORDER BY domain_key LIMIT ?3;");
        std::string upper = state->prefix;
        upper.back() = static_cast<char>(upper.back() + 1);
        if (!stmt || !stmt.BindText(1, state->prefix) || !stmt.BindText(2, upper) ||
            !stmt.BindInt64(3, static_cast<std::int64_t>(state->limit))) {
            return;
        }

        while (true) {
            const int rc = stmt.Step();
            if (rc == 1) {
                state->reply.entries.push_back({stmt.ColumnText(0), stmt.ColumnText(1),
                                                static_cast<std::uint64_t>(stmt.ColumnInt64(2))});
                continue;
            }

            state->ok = (rc == 0);
            break;
        }
    }
};

struct ListWorkCompletion {
    std::shared_ptr<ListTaskState> state;

    void operator()() const
    {
        if (!state->ok) {
            const proto::ErrorDetail err{"SQLite prefix scan failed"};
            state->responder->Reply(state->client_id, state->req_id, proto::settings::kServiceId,
                                    static_cast<std::uint32_t>(proto::settings::Method::ListPrefix),
                                    Status::InternalError, proto::EncodeDto(err));
            return;
        }

        state->responder->Reply(state->client_id, state->req_id, proto::settings::kServiceId,
                                static_cast<std::uint32_t>(proto::settings::Method::ListPrefix),
                                Status::Ok, proto::EncodeDto(state->reply));
    }
};

class SettingsService final : public IServiceModule {
public:
    explicit SettingsService(const std::filesystem::path &db_path) : db_path_(db_path)
    {
        EnsureOpen();
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return {proto::settings::kServiceId, proto::settings::kServiceName,
                "Scoped system and application settings backed by SQLite WAL", true,
                kSettingsMethods};
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        using Method = proto::settings::Method;
        static constexpr std::array<std::pair<Method, MethodHandler>, 4> kHandlers = {{
            {Method::Get, &SettingsService::HandleGet},
            {Method::Set, &SettingsService::HandleSet},
            {Method::Remove, &SettingsService::HandleRemove},
            {Method::ListPrefix, &SettingsService::HandleListPrefix},
        }};

        const auto method = static_cast<Method>(ctx.method_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == method) {
                (this->*handler)(ctx);
                return;
            }
        }

        ctx.ReplyError(Status::NotFound, "Unknown settings method");
    }

    Status HandleSubscribe(const ServiceSubscribeContext &ctx) override
    {
        if (ctx.topic_id != static_cast<std::uint32_t>(proto::settings::Topic::Changed)) {
            return Status::NotFound;
        }

        proto::settings::WatchChanged filter;
        if (!proto::DecodeDto(ctx.filter_payload, filter)) {
            return Status::InvalidArgument;
        }

        if (!filter.prefix.empty() && !CanAccessKey(*ctx.peer, filter.prefix, false)) {
            return Status::PermissionDenied;
        }

        subscriptions_.push_back(
            {ctx.client_id, ctx.sub_id, std::move(filter.prefix), *ctx.peer, ctx.responder});
        return Status::Ok;
    }

    void HandleUnsubscribe(ClientId client_id, std::uint64_t sub_id) override
    {
        std::erase_if(subscriptions_, [client_id, sub_id](const Subscription &sub) {
            return sub.client_id == client_id && sub.sub_id == sub_id;
        });
    }

    void OnClientDisconnected(ClientId client_id) override
    {
        std::erase_if(subscriptions_,
                      [client_id](const Subscription &sub) { return sub.client_id == client_id; });
    }

    void NotifySubscribers(const proto::settings::ChangedEvent &event)
    {
        const auto bytes = proto::EncodeDto(event);
        for (const auto &sub : subscriptions_) {
            if (!sub.responder) {
                continue;
            }

            if (!sub.prefix.empty() && !event.key.starts_with(sub.prefix)) {
                continue;
            }

            if (!CanAccessKey(sub.peer, event.key, false)) {
                continue;
            }

            sub.responder->EmitEvent(sub.client_id, sub.sub_id, proto::settings::kServiceId,
                                     static_cast<std::uint32_t>(proto::settings::Topic::Changed),
                                     bytes);
        }
    }

private:
    using MethodHandler = void (SettingsService::*)(const ServiceCallContext &);

    struct Subscription {
        ClientId client_id{0};
        std::uint64_t sub_id{0};
        std::string prefix;
        PeerIdentity peer;
        ServiceResponder *responder{nullptr};
    };

    struct SetWorkCompletion {
        std::shared_ptr<SetTaskState> state;

        void operator()() const
        {
            if (!state->ok) {
                const proto::ErrorDetail err{"SQLite write failed"};
                state->responder->Reply(state->client_id, state->req_id,
                                        proto::settings::kServiceId,
                                        static_cast<std::uint32_t>(proto::settings::Method::Set),
                                        Status::InternalError, proto::EncodeDto(err));
                return;
            }

            proto::settings::GetReply reply;
            reply.found = true;
            reply.entry = {state->key, state->value_json, state->now_ms};
            state->responder->Reply(state->client_id, state->req_id, proto::settings::kServiceId,
                                    static_cast<std::uint32_t>(proto::settings::Method::Set),
                                    Status::Ok, proto::EncodeDto(reply));
            state->service->NotifySubscribers(
                {state->key, state->value_json, false, state->now_ms});
        }
    };

    struct RemoveWorkCompletion {
        std::shared_ptr<RemoveTaskState> state;

        void operator()() const
        {
            if (!state->ok) {
                const proto::ErrorDetail err{"SQLite delete failed"};
                state->responder->Reply(state->client_id, state->req_id,
                                        proto::settings::kServiceId,
                                        static_cast<std::uint32_t>(proto::settings::Method::Remove),
                                        Status::InternalError, proto::EncodeDto(err));
                return;
            }

            proto::settings::GetReply reply;
            reply.found = state->removed;
            state->responder->Reply(state->client_id, state->req_id, proto::settings::kServiceId,
                                    static_cast<std::uint32_t>(proto::settings::Method::Remove),
                                    Status::Ok, proto::EncodeDto(reply));

            if (state->removed) {
                state->service->NotifySubscribers({state->key, {}, true, state->now_ms});
            }
        }
    };

    bool EnsureOpen()
    {
        std::lock_guard<std::mutex> lock(db_mutex_);
        if (db_.IsOpen()) {
            return true;
        }

        if (!db_.Open(db_path_)) {
            return false;
        }

        return db_.Execute("CREATE TABLE IF NOT EXISTS kv_entries ("
                           "domain_key TEXT PRIMARY KEY NOT NULL,"
                           "value_json TEXT NOT NULL,"
                           "updated_ms INTEGER NOT NULL);");
    }

    void HandleGet(const ServiceCallContext &ctx)
    {
        proto::settings::Get req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidSettingsKey(req.key)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid settings key");
            return;
        }

        if (!CanAccessKey(*ctx.peer, req.key, false)) {
            ctx.ReplyError(Status::PermissionDenied, "Settings domain read denied");
            return;
        }

        if (!EnsureOpen()) {
            ctx.ReplyError(Status::Unavailable, "Settings SQLite store unavailable");
            return;
        }

        auto state = std::make_shared<GetTaskState>();
        state->db = &db_;
        state->mutex = &db_mutex_;
        state->responder = ctx.responder;
        state->client_id = ctx.client_id;
        state->req_id = ctx.req_id;
        state->key = std::move(req.key);

        if (!ctx.responder->Workers().Submit(GetWorkRunner{state}, GetWorkCompletion{state})) {
            ctx.ReplyError(Status::Busy, "Worker queue full");
        }
    }

    void HandleSet(const ServiceCallContext &ctx)
    {
        proto::settings::Set req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidSettingsKey(req.key)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid settings set request");
            return;
        }

        if (nlohmann::json::parse(req.value_json, nullptr, false).is_discarded()) {
            ctx.ReplyError(Status::InvalidArgument, "value_json must be valid JSON");
            return;
        }

        if (!CanAccessKey(*ctx.peer, req.key, true)) {
            ctx.ReplyError(Status::PermissionDenied, "Settings domain write denied");
            return;
        }

        if (!EnsureOpen()) {
            ctx.ReplyError(Status::Unavailable, "Settings SQLite store unavailable");
            return;
        }

        auto state = std::make_shared<SetTaskState>();
        state->service = this;
        state->db = &db_;
        state->mutex = &db_mutex_;
        state->responder = ctx.responder;
        state->client_id = ctx.client_id;
        state->req_id = ctx.req_id;
        state->key = std::move(req.key);
        state->value_json = std::move(req.value_json);
        state->now_ms = NowEpochMs();

        if (!ctx.responder->Workers().Submit(SetWorkRunner{state}, SetWorkCompletion{state})) {
            ctx.ReplyError(Status::Busy, "Worker queue full");
        }
    }

    void HandleRemove(const ServiceCallContext &ctx)
    {
        proto::settings::Remove req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidSettingsKey(req.key)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid settings key");
            return;
        }

        if (!CanAccessKey(*ctx.peer, req.key, true)) {
            ctx.ReplyError(Status::PermissionDenied, "Settings domain write denied");
            return;
        }

        if (!EnsureOpen()) {
            ctx.ReplyError(Status::Unavailable, "Settings SQLite store unavailable");
            return;
        }

        auto state = std::make_shared<RemoveTaskState>();
        state->service = this;
        state->db = &db_;
        state->mutex = &db_mutex_;
        state->responder = ctx.responder;
        state->client_id = ctx.client_id;
        state->req_id = ctx.req_id;
        state->key = std::move(req.key);
        state->now_ms = NowEpochMs();

        if (!ctx.responder->Workers().Submit(RemoveWorkRunner{state},
                                             RemoveWorkCompletion{state})) {
            ctx.ReplyError(Status::Busy, "Worker queue full");
        }
    }

    void HandleListPrefix(const ServiceCallContext &ctx)
    {
        proto::settings::ListPrefix req;
        if (!proto::DecodeDto(ctx.payload, req) || req.prefix.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "Non-empty settings prefix is required");
            return;
        }

        if (!CanAccessKey(*ctx.peer, req.prefix, false)) {
            ctx.ReplyError(Status::PermissionDenied, "Settings domain prefix denied");
            return;
        }

        if (!EnsureOpen()) {
            ctx.ReplyError(Status::Unavailable, "Settings SQLite store unavailable");
            return;
        }

        auto state = std::make_shared<ListTaskState>();
        state->db = &db_;
        state->mutex = &db_mutex_;
        state->responder = ctx.responder;
        state->client_id = ctx.client_id;
        state->req_id = ctx.req_id;
        state->prefix = std::move(req.prefix);
        state->limit = std::clamp<std::uint32_t>(req.limit, 1, 512);

        if (!ctx.responder->Workers().Submit(ListWorkRunner{state}, ListWorkCompletion{state})) {
            ctx.ReplyError(Status::Busy, "Worker queue full");
        }
    }

    std::filesystem::path db_path_;
    std::mutex db_mutex_;
    SqliteDatabase db_;
    std::vector<Subscription> subscriptions_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateSettingsService(const std::filesystem::path &db_path)
{
    return std::make_unique<SettingsService>(db_path);
}

} // namespace prism::svc
