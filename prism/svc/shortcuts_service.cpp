#include "prism/contracts/shortcut_keys.hpp"
#include "prism/protocols/shortcuts_descriptor.hpp"
#include "prism/svc/service_module.hpp"

#include "sqlite_store_p.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prism::svc {

namespace {

constexpr std::uint32_t kValidModifierMask = contracts::kShortcutModMask;
constexpr std::size_t kMaxShortcutIdLen = 96U;
constexpr std::size_t kMaxTextLen = 256U;
constexpr std::size_t kMaxShortcutsPerClient = 128U;
constexpr std::size_t kMaxTotalShortcuts = 512U;

constexpr std::uint32_t kAsciiUpperA = 0x0041u;
constexpr std::uint32_t kAsciiUpperZ = 0x005Au;
constexpr std::uint32_t kAsciiCaseDelta = 0x0020u;
constexpr std::uint32_t kXkbFunctionKeyMin = 0xFFBEu;
constexpr std::uint32_t kXkbFunctionKeyMax = 0xFFFFu;
constexpr std::uint32_t kXkbPrintKey = 0xFF61u;
constexpr std::uint32_t kXkbMediaKeyMin = 0x1008FF00u;
constexpr std::uint32_t kXkbMediaKeyMax = 0x1008FFFFu;

bool ValidIdentifier(std::string_view value) noexcept
{
    if (value.empty() || value.size() > kMaxShortcutIdLen) {
        return false;
    }
    for (const char ch : value) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool HasPeerCapability(const PeerIdentity *peer, std::string_view cap) noexcept
{
    if (!peer) {
        return false;
    }
    if (peer->privileged) {
        return true;
    }
    for (const auto &owned : peer->capabilities) {
        if (owned == cap) {
            return true;
        }
    }
    return false;
}

std::uint32_t NormalizeKeysym(std::uint32_t keysym) noexcept
{
    if (keysym >= kAsciiUpperA && keysym <= kAsciiUpperZ) {
        return keysym + kAsciiCaseDelta;
    }
    return keysym;
}

bool IsStandaloneAllowedKeysym(std::uint32_t keysym) noexcept
{
    return (keysym >= kXkbFunctionKeyMin && keysym <= kXkbFunctionKeyMax) ||
           keysym == kXkbPrintKey || (keysym >= kXkbMediaKeyMin && keysym <= kXkbMediaKeyMax);
}

bool ValidTrigger(proto::shortcuts::TriggerMode mode) noexcept
{
    return static_cast<std::uint8_t>(mode) <=
           static_cast<std::uint8_t>(proto::shortcuts::TriggerMode::OnRepeat);
}

bool ValidContext(proto::shortcuts::ShortcutContext ctx) noexcept
{
    return static_cast<std::uint8_t>(ctx) <=
           static_cast<std::uint8_t>(proto::shortcuts::ShortcutContext::LockScreen);
}

bool ValidScope(proto::shortcuts::ShortcutScope scope) noexcept
{
    return static_cast<std::uint8_t>(scope) <=
           static_cast<std::uint8_t>(proto::shortcuts::ShortcutScope::CompositorReserved);
}

bool ValidRouteKind(proto::shortcuts::RouteKind kind) noexcept
{
    return static_cast<std::uint8_t>(kind) <=
           static_cast<std::uint8_t>(proto::shortcuts::RouteKind::DaemonDispatch);
}

bool ValidWmAction(proto::shortcuts::WmActionKind action) noexcept
{
    return static_cast<std::uint16_t>(action) <=
           static_cast<std::uint16_t>(proto::shortcuts::WmActionKind::CloseFocused);
}

proto::shortcuts::KeyCombo SanitizeCombo(proto::shortcuts::KeyCombo combo) noexcept
{
    combo.modifiers &= kValidModifierMask;
    combo.keysym = NormalizeKeysym(combo.keysym);
    return combo;
}

bool ValidComboForScope(const proto::shortcuts::KeyCombo &combo,
                        proto::shortcuts::ShortcutScope scope) noexcept
{
    if (combo.keysym == 0U || !ValidTrigger(combo.trigger) || !ValidContext(combo.context)) {
        return false;
    }
    if (scope == proto::shortcuts::ShortcutScope::AppGlobal && combo.modifiers == 0U &&
        !IsStandaloneAllowedKeysym(combo.keysym)) {
        return false;
    }
    return true;
}

struct ComboKey {
    std::uint8_t context{0};
    std::uint8_t trigger{0};
    std::uint32_t modifiers{0};
    std::uint32_t keysym{0};

    bool operator==(const ComboKey &) const noexcept = default;
};

struct ComboKeyHash {
    std::size_t operator()(const ComboKey &k) const noexcept
    {
        std::uint64_t h = static_cast<std::uint64_t>(k.keysym);
        h ^= (static_cast<std::uint64_t>(k.modifiers) << 32U);
        h ^= (static_cast<std::uint64_t>(k.context) << 40U);
        h ^= (static_cast<std::uint64_t>(k.trigger) << 48U);
        h ^= (h >> 33U);
        h *= 0xff51afd7ed558ccdULL;
        h ^= (h >> 33U);
        return static_cast<std::size_t>(h);
    }
};

ComboKey MakeComboKey(const proto::shortcuts::KeyCombo &combo) noexcept
{
    return {static_cast<std::uint8_t>(combo.context), static_cast<std::uint8_t>(combo.trigger),
            combo.modifiers, combo.keysym};
}

class ShortcutsService final : public IServiceModule {
public:
    explicit ShortcutsService(const std::filesystem::path &db_path) : db_path_(db_path)
    {
        OpenAndLoadOverrides();
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return proto::shortcuts::kServiceDescriptor;
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        using proto::shortcuts::Method;
        switch (static_cast<Method>(ctx.method_id)) {
        case Method::Register:
            HandleRegister(ctx);
            return;
        case Method::Unregister:
            HandleUnregister(ctx);
            return;
        case Method::List:
            HandleList(ctx);
            return;
        case Method::SetOverride:
            HandleSetOverride(ctx);
            return;
        case Method::ResetOverride:
            HandleResetOverride(ctx);
            return;
        case Method::GetCompiledTable:
            HandleGetCompiledTable(ctx);
            return;
        case Method::ReportTriggered:
            HandleReportTriggered(ctx);
            return;
        }
        ctx.ReplyError(Status::NotFound, "Unknown prism.shortcuts method");
    }

    Status HandleSubscribe(const ServiceSubscribeContext &ctx) override
    {
        using proto::shortcuts::Topic;
        switch (static_cast<Topic>(ctx.topic_id)) {
        case Topic::TableEvents:
            table_subs_.push_back({ctx.client_id, ctx.sub_id, ctx.responder});
            return Status::Ok;
        case Topic::TriggeredEvents:
            triggered_subs_.push_back({ctx.client_id, ctx.sub_id, ctx.responder});
            return Status::Ok;
        case Topic::RegistryEvents:
            registry_subs_.push_back({ctx.client_id, ctx.sub_id, ctx.responder});
            return Status::Ok;
        }
        return Status::NotFound;
    }

    void HandleUnsubscribe(ClientId client_id, std::uint64_t sub_id) override
    {
        const auto match = [client_id, sub_id](const Subscription &sub) {
            return sub.client_id == client_id && sub.sub_id == sub_id;
        };
        std::erase_if(table_subs_, match);
        std::erase_if(triggered_subs_, match);
        std::erase_if(registry_subs_, match);
    }

    void OnClientDisconnected(ClientId client_id) override
    {
        const auto match_client = [client_id](const Subscription &sub) {
            return sub.client_id == client_id;
        };
        std::erase_if(table_subs_, match_client);
        std::erase_if(triggered_subs_, match_client);
        std::erase_if(registry_subs_, match_client);

        bool removed_any = false;
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (it->second.owner_client == client_id) {
                it = entries_.erase(it);
                removed_any = true;
            } else {
                ++it;
            }
        }
        if (removed_any) {
            RecompileAndBroadcast();
        }
    }

private:
    struct Subscription {
        ClientId client_id{0};
        std::uint64_t sub_id{0};
        ServiceResponder *responder{nullptr};
    };

    struct UserOverride {
        proto::shortcuts::KeyCombo combo;
        bool disabled{false};
    };

    struct OwnedEntry {
        ClientId owner_client{0};
        std::string owner_app_id;
        std::uint64_t binding_id{0};
        std::uint64_t register_order{0};
        proto::shortcuts::ShortcutSpec spec;
        proto::shortcuts::KeyCombo effective_combo;
        bool overridden{false};
        bool disabled{false};
        bool active{false};
        std::string conflict_owner;
    };

    void OpenAndLoadOverrides()
    {
        if (db_path_.empty()) {
            return;
        }
        if (!db_.Open(db_path_)) {
            return;
        }
        (void)db_.Execute("CREATE TABLE IF NOT EXISTS shortcut_overrides ("
                          "shortcut_id TEXT PRIMARY KEY NOT NULL,"
                          "modifiers INTEGER NOT NULL,"
                          "keysym INTEGER NOT NULL,"
                          "trigger_mode INTEGER NOT NULL,"
                          "context INTEGER NOT NULL,"
                          "disabled INTEGER NOT NULL"
                          ");");

        auto stmt = db_.Prepare("SELECT shortcut_id, modifiers, keysym, trigger_mode, context, "
                                "disabled FROM shortcut_overrides;");
        while (stmt && stmt.Step() == 1) {
            const std::string id = stmt.ColumnText(0);
            if (!ValidIdentifier(id)) {
                continue;
            }
            UserOverride ov{};
            ov.combo.modifiers = static_cast<std::uint32_t>(stmt.ColumnInt64(1));
            ov.combo.keysym = static_cast<std::uint32_t>(stmt.ColumnInt64(2));
            ov.combo.trigger = static_cast<proto::shortcuts::TriggerMode>(stmt.ColumnInt64(3));
            ov.combo.context = static_cast<proto::shortcuts::ShortcutContext>(stmt.ColumnInt64(4));
            ov.combo = SanitizeCombo(ov.combo);
            ov.disabled = (stmt.ColumnInt64(5) != 0);
            overrides_.emplace(id, ov);
        }
    }

    bool PersistOverride(std::string_view shortcut_id, const UserOverride &ov)
    {
        if (!db_.IsOpen()) {
            return true;
        }
        auto stmt = db_.Prepare(
            "INSERT INTO shortcut_overrides (shortcut_id, modifiers, keysym, trigger_mode, "
            "context, disabled) VALUES (?1, ?2, ?3, ?4, ?5, ?6) "
            "ON CONFLICT(shortcut_id) DO UPDATE SET modifiers=excluded.modifiers, "
            "keysym=excluded.keysym, trigger_mode=excluded.trigger_mode, "
            "context=excluded.context, disabled=excluded.disabled;");
        if (!stmt) {
            return false;
        }
        stmt.BindText(1, shortcut_id);
        stmt.BindInt64(2, static_cast<std::int64_t>(ov.combo.modifiers));
        stmt.BindInt64(3, static_cast<std::int64_t>(ov.combo.keysym));
        stmt.BindInt64(4, static_cast<std::int64_t>(ov.combo.trigger));
        stmt.BindInt64(5, static_cast<std::int64_t>(ov.combo.context));
        stmt.BindInt64(6, ov.disabled ? 1 : 0);
        return stmt.Step() == 0;
    }

    bool ErasePersistedOverride(std::string_view shortcut_id)
    {
        if (!db_.IsOpen()) {
            return true;
        }
        auto stmt = db_.Prepare("DELETE FROM shortcut_overrides WHERE shortcut_id = ?1;");
        if (!stmt) {
            return false;
        }
        stmt.BindText(1, shortcut_id);
        return stmt.Step() == 0;
    }

    std::size_t CountClientEntries(ClientId client_id) const noexcept
    {
        std::size_t count = 0U;
        for (const auto &[id, entry] : entries_) {
            (void)id;
            if (entry.owner_client == client_id) {
                ++count;
            }
        }
        return count;
    }

    bool CanRegisterSpec(const ServiceCallContext &ctx,
                         const proto::shortcuts::ShortcutSpec &spec) const noexcept
    {
        if (!ValidIdentifier(spec.shortcut_id) || spec.title.size() > kMaxTextLen ||
            spec.category.size() > kMaxTextLen || !ValidScope(spec.scope) ||
            !ValidRouteKind(spec.route_kind) || !ValidWmAction(spec.wm_action)) {
            return false;
        }
        if (spec.scope != proto::shortcuts::ShortcutScope::AppGlobal &&
            !HasPeerCapability(ctx.peer, PRISM_SVC_CAP_SHORTCUTS_SYSTEM)) {
            return false;
        }
        if (spec.route_kind == proto::shortcuts::RouteKind::CompositorLocal &&
            !HasPeerCapability(ctx.peer, PRISM_SVC_CAP_SHORTCUTS_COMPOSITOR)) {
            return false;
        }
        return ValidComboForScope(spec.default_combo, spec.scope);
    }

    void HandleRegister(const ServiceCallContext &ctx)
    {
        proto::shortcuts::Register req;
        if (!proto::DecodeDto(ctx.payload, req) || req.items.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid shortcuts.register request");
            return;
        }

        const std::string owner_app = ctx.peer ? ctx.peer->app_id : std::string{};
        std::size_t owned_count = CountClientEntries(ctx.client_id);
        std::vector<std::string> touched_ids;
        touched_ids.reserve(req.items.size());

        proto::shortcuts::RegisterReply reply;
        reply.results.reserve(req.items.size());

        bool mutated = false;
        for (auto &raw_spec : req.items) {
            raw_spec.default_combo = SanitizeCombo(raw_spec.default_combo);

            proto::shortcuts::RegisterItemResult item_res{};
            item_res.shortcut_id = raw_spec.shortcut_id;

            if (!CanRegisterSpec(ctx, raw_spec)) {
                item_res.status = proto::shortcuts::RegisterStatus::Rejected;
                reply.results.push_back(std::move(item_res));
                continue;
            }

            const auto existing = entries_.find(raw_spec.shortcut_id);
            if (existing != entries_.end() && existing->second.owner_client != ctx.client_id) {
                item_res.status = proto::shortcuts::RegisterStatus::Conflict;
                item_res.conflict_owner = existing->second.spec.shortcut_id;
                reply.results.push_back(std::move(item_res));
                continue;
            }

            if (existing == entries_.end()) {
                if (owned_count >= kMaxShortcutsPerClient ||
                    entries_.size() >= kMaxTotalShortcuts) {
                    item_res.status = proto::shortcuts::RegisterStatus::Rejected;
                    reply.results.push_back(std::move(item_res));
                    continue;
                }
                OwnedEntry entry{};
                entry.owner_client = ctx.client_id;
                entry.owner_app_id = owner_app;
                entry.binding_id = next_binding_id_++;
                entry.register_order = next_register_order_++;
                entry.spec = std::move(raw_spec);
                const std::string id = entry.spec.shortcut_id;
                entries_.emplace(id, std::move(entry));
                ++owned_count;
                touched_ids.push_back(id);
            } else {
                existing->second.spec = std::move(raw_spec);
                existing->second.owner_app_id = owner_app;
                touched_ids.push_back(existing->first);
            }
            mutated = true;
            reply.results.push_back(std::move(item_res));
        }

        if (mutated) {
            RecompileAndBroadcast();
        }

        for (auto &res : reply.results) {
            if (res.status == proto::shortcuts::RegisterStatus::Rejected) {
                continue;
            }
            const auto it = entries_.find(res.shortcut_id);
            if (it == entries_.end() || it->second.owner_client != ctx.client_id) {
                continue;
            }
            res.binding_id = it->second.binding_id;
            res.effective_combo = it->second.effective_combo;
            res.conflict_owner = it->second.conflict_owner;
            if (it->second.disabled) {
                res.status = proto::shortcuts::RegisterStatus::Disabled;
            } else if (it->second.active) {
                res.status = proto::shortcuts::RegisterStatus::Active;
            } else {
                res.status = proto::shortcuts::RegisterStatus::Conflict;
            }
        }

        ctx.ReplyDto(reply);
    }

    void HandleUnregister(const ServiceCallContext &ctx)
    {
        proto::shortcuts::Unregister req;
        if (!proto::DecodeDto(ctx.payload, req) || req.shortcut_ids.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid shortcuts.unregister request");
            return;
        }

        bool removed_any = false;
        for (const auto &id : req.shortcut_ids) {
            const auto it = entries_.find(id);
            if (it != entries_.end() && it->second.owner_client == ctx.client_id) {
                entries_.erase(it);
                removed_any = true;
            }
        }
        if (removed_any) {
            RecompileAndBroadcast();
        }
        ctx.ReplyDto(proto::shortcuts::AckReply{removed_any});
    }

    void HandleList(const ServiceCallContext &ctx)
    {
        proto::shortcuts::ListReply reply{};
        reply.revision = revision_;
        reply.items.reserve(entries_.size());
        for (const auto &[id, entry] : entries_) {
            (void)id;
            proto::shortcuts::ShortcutState state{};
            state.shortcut_id = entry.spec.shortcut_id;
            state.owner_app_id = entry.owner_app_id;
            state.title = entry.spec.title;
            state.category = entry.spec.category;
            state.default_combo = entry.spec.default_combo;
            state.effective_combo = entry.effective_combo;
            state.overridden = entry.overridden;
            state.disabled = entry.disabled;
            state.active = entry.active;
            state.conflict_owner = entry.conflict_owner;
            state.scope = entry.spec.scope;
            state.route_kind = entry.spec.route_kind;
            reply.items.push_back(std::move(state));
        }

        std::sort(
            reply.items.begin(), reply.items.end(),
            [](const proto::shortcuts::ShortcutState &a, const proto::shortcuts::ShortcutState &b) {
                if (a.category != b.category) {
                    return a.category < b.category;
                }
                return a.shortcut_id < b.shortcut_id;
            });
        ctx.ReplyDto(reply);
    }

    void HandleSetOverride(const ServiceCallContext &ctx)
    {
        proto::shortcuts::SetOverride req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidIdentifier(req.shortcut_id)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid shortcuts.set_override request");
            return;
        }

        req.combo = SanitizeCombo(req.combo);
        if (!req.disabled &&
            !ValidComboForScope(req.combo, proto::shortcuts::ShortcutScope::SystemShell)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid key combination for override");
            return;
        }

        const auto existing = entries_.find(req.shortcut_id);
        if (existing != entries_.end() &&
            existing->second.spec.scope == proto::shortcuts::ShortcutScope::CompositorReserved) {
            ctx.ReplyError(Status::PermissionDenied,
                           "Cannot override CompositorReserved shortcuts");
            return;
        }

        UserOverride ov{req.combo, req.disabled};
        if (!PersistOverride(req.shortcut_id, ov)) {
            ctx.ReplyError(Status::InternalError, "Failed to persist shortcut override");
            return;
        }
        overrides_[req.shortcut_id] = ov;
        RecompileAndBroadcast();
        ctx.ReplyDto(proto::shortcuts::AckReply{true});
    }

    void HandleResetOverride(const ServiceCallContext &ctx)
    {
        proto::shortcuts::ResetOverride req;
        if (!proto::DecodeDto(ctx.payload, req) || !ValidIdentifier(req.shortcut_id)) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid shortcuts.reset_override request");
            return;
        }

        const bool had = overrides_.erase(req.shortcut_id) > 0U;
        (void)ErasePersistedOverride(req.shortcut_id);
        if (had) {
            RecompileAndBroadcast();
        }
        ctx.ReplyDto(proto::shortcuts::AckReply{had});
    }

    void HandleGetCompiledTable(const ServiceCallContext &ctx)
    {
        ctx.ReplyDto(compiled_);
    }

    void HandleReportTriggered(const ServiceCallContext &ctx)
    {
        proto::shortcuts::ReportTriggered req;
        if (!proto::DecodeDto(ctx.payload, req) || req.binding_id == 0U) {
            ctx.ReplyError(Status::InvalidArgument, "Invalid shortcuts.report_triggered request");
            return;
        }

        const auto id_it = active_by_binding_id_.find(req.binding_id);
        if (id_it == active_by_binding_id_.end()) {
            ctx.ReplyDto(proto::shortcuts::AckReply{false});
            return;
        }
        const auto entry_it = entries_.find(id_it->second);
        if (entry_it == entries_.end() || !entry_it->second.active) {
            ctx.ReplyDto(proto::shortcuts::AckReply{false});
            return;
        }

        const auto &entry = entry_it->second;
        proto::shortcuts::TriggeredEvent ev{};
        ev.shortcut_id = entry.spec.shortcut_id;
        ev.binding_id = entry.binding_id;
        ev.combo = entry.effective_combo;
        ev.serial = req.serial;
        ev.timestamp_ns = req.timestamp_ns;
        const auto payload = proto::EncodeDto(ev);

        bool delivered = false;
        const auto subs = triggered_subs_;
        for (const auto &sub : subs) {
            if (sub.client_id == entry.owner_client && sub.responder) {
                sub.responder->EmitEvent(
                    sub.client_id, sub.sub_id, proto::shortcuts::kServiceId,
                    static_cast<std::uint32_t>(proto::shortcuts::Topic::TriggeredEvents), payload);
                delivered = true;
            }
        }
        ctx.ReplyDto(proto::shortcuts::AckReply{delivered});
    }

    void RecompileAndBroadcast()
    {
        std::vector<OwnedEntry *> ordered;
        ordered.reserve(entries_.size());
        for (auto &[id, entry] : entries_) {
            (void)id;
            const auto ov_it = overrides_.find(entry.spec.shortcut_id);
            if (ov_it != overrides_.end() &&
                entry.spec.scope != proto::shortcuts::ShortcutScope::CompositorReserved) {
                entry.overridden = true;
                entry.disabled = ov_it->second.disabled;
                entry.effective_combo = ov_it->second.combo;
            } else {
                entry.overridden = false;
                entry.disabled = false;
                entry.effective_combo = entry.spec.default_combo;
            }
            entry.active = false;
            entry.conflict_owner.clear();
            ordered.push_back(&entry);
        }

        std::sort(ordered.begin(), ordered.end(), [](const OwnedEntry *a, const OwnedEntry *b) {
            const bool a_res = a->spec.scope == proto::shortcuts::ShortcutScope::CompositorReserved;
            const bool b_res = b->spec.scope == proto::shortcuts::ShortcutScope::CompositorReserved;
            if (a_res != b_res) {
                return a_res;
            }
            if (a->overridden != b->overridden) {
                return a->overridden;
            }
            if (a->spec.scope != b->spec.scope) {
                return static_cast<std::uint8_t>(a->spec.scope) >
                       static_cast<std::uint8_t>(b->spec.scope);
            }
            return a->register_order < b->register_order;
        });

        proto::shortcuts::CompiledTableSnapshot next{};
        next.revision = ++revision_;
        next.bindings.reserve(ordered.size());

        std::unordered_map<ComboKey, std::string, ComboKeyHash> claimed;
        claimed.reserve(ordered.size());
        active_by_binding_id_.clear();
        active_by_binding_id_.reserve(ordered.size());

        for (OwnedEntry *entry : ordered) {
            if (entry->disabled || entry->effective_combo.keysym == 0U) {
                continue;
            }
            const ComboKey key = MakeComboKey(entry->effective_combo);
            const auto hit = claimed.find(key);
            if (hit != claimed.end()) {
                entry->conflict_owner = hit->second;
                continue;
            }

            claimed.emplace(key, entry->spec.shortcut_id);
            entry->active = true;
            active_by_binding_id_.emplace(entry->binding_id, entry->spec.shortcut_id);

            proto::shortcuts::CompiledBinding compiled{};
            compiled.binding_id = entry->binding_id;
            compiled.combo = entry->effective_combo;
            compiled.route_kind = entry->spec.route_kind;
            compiled.wm_action = entry->spec.wm_action;
            compiled.wm_arg = entry->spec.wm_arg;
            compiled.allow_on_lockscreen = entry->spec.allow_on_lockscreen;
            next.bindings.push_back(std::move(compiled));
        }

        compiled_ = std::move(next);

        if (!table_subs_.empty()) {
            const auto table_payload = proto::EncodeDto(compiled_);
            const auto subs = table_subs_;
            for (const auto &sub : subs) {
                if (sub.responder) {
                    sub.responder->EmitEvent(
                        sub.client_id, sub.sub_id, proto::shortcuts::kServiceId,
                        static_cast<std::uint32_t>(proto::shortcuts::Topic::TableEvents),
                        table_payload);
                }
            }
        }

        if (!registry_subs_.empty()) {
            const proto::shortcuts::RegistryEvent rev_ev{revision_};
            const auto rev_payload = proto::EncodeDto(rev_ev);
            const auto subs = registry_subs_;
            for (const auto &sub : subs) {
                if (sub.responder) {
                    sub.responder->EmitEvent(
                        sub.client_id, sub.sub_id, proto::shortcuts::kServiceId,
                        static_cast<std::uint32_t>(proto::shortcuts::Topic::RegistryEvents),
                        rev_payload);
                }
            }
        }
    }

    std::filesystem::path db_path_;
    SqliteDatabase db_;
    std::uint64_t revision_{1};
    std::uint64_t next_binding_id_{1};
    std::uint64_t next_register_order_{1};
    std::unordered_map<std::string, UserOverride> overrides_;
    std::unordered_map<std::string, OwnedEntry> entries_;
    std::unordered_map<std::uint64_t, std::string> active_by_binding_id_;
    proto::shortcuts::CompiledTableSnapshot compiled_{};
    std::vector<Subscription> table_subs_;
    std::vector<Subscription> triggered_subs_;
    std::vector<Subscription> registry_subs_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateShortcutsService(const std::filesystem::path &db_path)
{
    return std::make_unique<ShortcutsService>(db_path);
}

} // namespace prism::svc
