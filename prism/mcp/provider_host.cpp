#include "provider_host.hpp"

#include "prism/mcp/provider_abi.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <iostream>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace prism::mcp {

namespace {

constexpr std::size_t kMaxUdsReplyBytes = 10U * 1024U * 1024U;
using Clock = std::chrono::steady_clock;

class ScopedFd {
public:
    explicit ScopedFd(int fd) noexcept : fd_(fd)
    {
    }

    ~ScopedFd()
    {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }

    ScopedFd(const ScopedFd &) = delete;
    ScopedFd &operator=(const ScopedFd &) = delete;

private:
    int fd_{-1};
};

int RemainingMs(Clock::time_point deadline) noexcept
{
    const auto now = Clock::now();
    if (now >= deadline) {
        return 0;
    }

    const auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    return static_cast<int>(std::max<std::int64_t>(1, diff));
}

bool WaitFdReady(int fd, short events, Clock::time_point deadline, std::string *diagnostic)
{
    while (true) {
        const int timeout_ms = RemainingMs(deadline);
        if (timeout_ms <= 0) {
            if (diagnostic) {
                *diagnostic = "Timed out communicating with UDS provider";
            }
            return false;
        }

        pollfd pfd{fd, events, 0};
        const int rc = ::poll(&pfd, 1, timeout_ms);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (diagnostic) {
                *diagnostic =
                    "poll() failed on provider UDS socket: " + std::string(std::strerror(errno));
            }
            return false;
        }
        if (rc == 0) {
            if (diagnostic) {
                *diagnostic = "Timed out communicating with UDS provider";
            }
            return false;
        }
        if ((pfd.revents & (POLLERR | POLLNVAL)) != 0) {
            if (diagnostic) {
                *diagnostic = "Provider UDS socket closed with error";
            }
            return false;
        }

        return true;
    }
}

bool SendUdsJsonLine(const std::filesystem::path &socket_path, const nlohmann::json &request,
                     int timeout_ms, nlohmann::json &out_reply, std::string *diagnostic)
{
    const std::string sock_str = socket_path.string();
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (diagnostic) {
            *diagnostic = "Failed to create AF_UNIX socket: " + std::string(std::strerror(errno));
        }
        return false;
    }

    ScopedFd guard(fd);
    const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);

    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (sock_str.size() >= sizeof(addr.sun_path)) {
        if (diagnostic) {
            *diagnostic = "Provider socket path exceeds UNIX_PATH_MAX";
        }
        return false;
    }
    std::memcpy(addr.sun_path, sock_str.c_str(), sock_str.size() + 1U);

    if (::connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
        if (errno != EINPROGRESS) {
            if (diagnostic) {
                *diagnostic =
                    "Cannot connect to provider socket '" + sock_str + "': " + std::strerror(errno);
            }
            return false;
        }
        if (!WaitFdReady(fd, POLLOUT, deadline, diagnostic)) {
            return false;
        }

        int sock_err = 0;
        socklen_t err_len = sizeof(sock_err);
        if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &sock_err, &err_len) != 0 || sock_err != 0) {
            if (diagnostic) {
                *diagnostic = "Cannot connect to provider socket '" + sock_str +
                              "': " + std::strerror(sock_err != 0 ? sock_err : errno);
            }
            return false;
        }
    }

    const std::string wire = request.dump() + "\n";
    std::size_t sent = 0;
    while (sent < wire.size()) {
        if (!WaitFdReady(fd, POLLOUT, deadline, diagnostic)) {
            return false;
        }
        const ssize_t n =
            ::send(fd, wire.data() + sent, wire.size() - sent, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            if (diagnostic) {
                *diagnostic = "Failed writing request to provider socket";
            }
            return false;
        }
        if (n == 0) {
            if (diagnostic) {
                *diagnostic = "Provider socket closed during send";
            }
            return false;
        }
        sent += static_cast<std::size_t>(n);
    }

    std::string raw;
    char buf[8192];
    while (true) {
        if (!WaitFdReady(fd, POLLIN, deadline, diagnostic)) {
            return false;
        }
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            if (diagnostic) {
                *diagnostic = "Failed reading provider reply: " + std::string(std::strerror(errno));
            }
            return false;
        }
        if (n == 0) {
            break;
        }
        if (raw.size() + static_cast<std::size_t>(n) > kMaxUdsReplyBytes) {
            if (diagnostic) {
                *diagnostic = "Provider reply exceeded 10 MiB wire cap";
            }
            return false;
        }
        raw.append(buf, static_cast<std::size_t>(n));
        if (const std::size_t nl = raw.find('\n'); nl != std::string::npos) {
            raw.resize(nl);
            break;
        }
    }

    if (raw.empty()) {
        if (diagnostic) {
            *diagnostic = "Empty reply from provider socket";
        }
        return false;
    }

    const auto parsed = nlohmann::json::parse(raw, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        if (diagnostic) {
            *diagnostic = "Malformed JSON reply from provider socket";
        }
        return false;
    }

    out_reply = parsed;
    return true;
}

std::filesystem::path ExpandSocketTemplate(std::string_view tmpl,
                                           std::string_view config_socket_key,
                                           const nlohmann::json &runtime_config)
{
    if (!config_socket_key.empty()) {
        if (const auto override_sock = GetJsonString(runtime_config, config_socket_key);
            override_sock && !override_sock->empty()) {
            return std::filesystem::path(*override_sock);
        }
    }

    std::string runtime_dir = "/tmp";
    if (const char *xdg = std::getenv(PRISM_MCP_ENV_XDG_RUNTIME_DIR); xdg && xdg[0] != '\0') {
        runtime_dir = xdg;
    }

    std::string expanded(tmpl);
    constexpr std::string_view kToken = "${runtime_dir}";
    std::size_t pos = 0;
    while ((pos = expanded.find(kToken, pos)) != std::string::npos) {
        expanded.replace(pos, kToken.size(), runtime_dir);
        pos += runtime_dir.size();
    }

    return std::filesystem::path(expanded);
}

class UdsMcpProvider final : public IMcpProvider {
public:
    UdsMcpProvider(const LoadedProviderPackage &pkg, const nlohmann::json &runtime_config)
        : id_(pkg.manifest.id),
          socket_path_(ExpandSocketTemplate(pkg.manifest.socket, pkg.manifest.config_socket_key,
                                            runtime_config)),
          transport_error_code_(pkg.manifest.transport_error_code.empty()
                                    ? std::string(PRISM_MCP_ERR_UNAVAILABLE)
                                    : pkg.manifest.transport_error_code),
          timeout_ms_(pkg.manifest.timeout_ms > 0 ? pkg.manifest.timeout_ms : 4000),
          supports_overview_(pkg.manifest.supports_overview),
          overview_order_(pkg.manifest.overview_order)
    {
    }

    std::string_view Id() const noexcept override
    {
        return id_;
    }

    bool SupportsOverview() const noexcept override
    {
        return supports_overview_;
    }

    int OverviewOrder() const noexcept override
    {
        return overview_order_;
    }

    ProviderInvokeReplyDto Invoke(std::string_view tool_name,
                                  const nlohmann::json &arguments) override
    {
        const ProviderInvokeRequestDto req{
            std::string(kProviderOpInvoke),
            std::string(tool_name),
            arguments.is_object() ? arguments : nlohmann::json::object(),
        };

        nlohmann::json raw_reply;
        std::string diag;
        if (!SendUdsJsonLine(socket_path_, nlohmann::json(req), timeout_ms_, raw_reply, &diag)) {
            return MakeProviderError(transport_error_code_, std::move(diag));
        }

        try {
            return raw_reply.get<ProviderInvokeReplyDto>();
        } catch (const std::exception &error) {
            return MakeProviderError(PRISM_MCP_ERR_INTERNAL_ERROR, error.what());
        }
    }

    ProviderOverviewReplyDto Overview() override
    {
        ProviderOverviewReplyDto out;
        if (!supports_overview_) {
            return out;
        }

        const nlohmann::json req{{"op", std::string(kProviderOpOverview)}};
        nlohmann::json raw_reply;
        if (!SendUdsJsonLine(socket_path_, req, std::min(timeout_ms_, 500), raw_reply, nullptr)) {
            return out;
        }

        try {
            return raw_reply.get<ProviderOverviewReplyDto>();
        } catch (...) {
            return out;
        }
    }

private:
    std::string id_;
    std::filesystem::path socket_path_;
    std::string transport_error_code_;
    int timeout_ms_{4000};
    bool supports_overview_{false};
    int overview_order_{100};
};

class PluginMcpProvider final : public IMcpProvider {
public:
    PluginMcpProvider(const LoadedProviderPackage &pkg, const nlohmann::json &runtime_config)
        : id_(pkg.manifest.id), supports_overview_(pkg.manifest.supports_overview),
          overview_order_(pkg.manifest.overview_order)
    {
        const std::filesystem::path lib_path = pkg.base_dir / pkg.manifest.library;
        dl_handle_ = ::dlopen(lib_path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!dl_handle_) {
            load_error_ = std::string("dlopen failed for '") + lib_path.string() +
                          "': " + (::dlerror() ? ::dlerror() : "unknown");
            return;
        }

        void *sym = ::dlsym(dl_handle_, PRISM_MCP_PROVIDER_ENTRY_SYMBOL);
        if (!sym) {
            load_error_ = "Missing symbol '" + std::string(PRISM_MCP_PROVIDER_ENTRY_SYMBOL) +
                          "' in '" + lib_path.string() + "'";
            Unload();
            return;
        }

        const auto entry_fn = reinterpret_cast<PrismMcpProviderEntryFn>(sym);
        vtable_ = entry_fn();
        if (!vtable_ || vtable_->abi_version != PRISM_MCP_PROVIDER_ABI_VERSION ||
            !vtable_->create || !vtable_->destroy || !vtable_->invoke || !vtable_->free_buffer) {
            load_error_ = "Incompatible MCP provider ABI in '" + lib_path.string() + "'";
            Unload();
            return;
        }

        const std::string cfg_str = runtime_config.dump();
        handle_ = vtable_->create(cfg_str.c_str());
        if (!handle_) {
            load_error_ = "Provider create() returned null for '" + id_ + "'";
            Unload();
            return;
        }
    }

    ~PluginMcpProvider() override
    {
        Unload();
    }

    bool Loaded() const noexcept
    {
        return handle_ != nullptr && vtable_ != nullptr;
    }

    const std::string &LoadError() const noexcept
    {
        return load_error_;
    }

    std::string_view Id() const noexcept override
    {
        return id_;
    }

    bool SupportsOverview() const noexcept override
    {
        return supports_overview_ && Loaded() && vtable_->overview != nullptr;
    }

    int OverviewOrder() const noexcept override
    {
        return overview_order_;
    }

    ProviderInvokeReplyDto Invoke(std::string_view tool_name,
                                  const nlohmann::json &arguments) override
    {
        if (!Loaded()) {
            return MakeProviderError(PRISM_MCP_ERR_UNAVAILABLE, load_error_);
        }

        const std::string tool_str(tool_name);
        const std::string args_str = arguments.is_object() ? arguments.dump() : std::string("{}");
        PrismMcpStringBuffer buf{nullptr, 0};

        const int ok = vtable_->invoke(handle_, tool_str.c_str(), args_str.c_str(), &buf);
        std::string raw;
        if (buf.data && buf.size > 0) {
            raw.assign(buf.data, buf.size);
        }
        vtable_->free_buffer(&buf);

        if (!ok || raw.empty()) {
            return MakeProviderError(PRISM_MCP_ERR_INTERNAL_ERROR,
                                     "Provider '" + id_ + "' returned empty reply");
        }

        const auto parsed = nlohmann::json::parse(raw, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object()) {
            return MakeProviderError(PRISM_MCP_ERR_INTERNAL_ERROR,
                                     "Provider '" + id_ + "' returned malformed JSON");
        }

        try {
            return parsed.get<ProviderInvokeReplyDto>();
        } catch (const std::exception &error) {
            return MakeProviderError(PRISM_MCP_ERR_INTERNAL_ERROR, error.what());
        }
    }

    ProviderOverviewReplyDto Overview() override
    {
        ProviderOverviewReplyDto out;
        if (!SupportsOverview()) {
            return out;
        }

        PrismMcpStringBuffer buf{nullptr, 0};
        const int ok = vtable_->overview(handle_, &buf);
        std::string raw;
        if (buf.data && buf.size > 0) {
            raw.assign(buf.data, buf.size);
        }
        vtable_->free_buffer(&buf);

        if (!ok || raw.empty()) {
            return out;
        }

        const auto parsed = nlohmann::json::parse(raw, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object()) {
            return out;
        }

        try {
            return parsed.get<ProviderOverviewReplyDto>();
        } catch (...) {
            return out;
        }
    }

private:
    void Unload() noexcept
    {
        if (handle_ && vtable_ && vtable_->destroy) {
            vtable_->destroy(handle_);
        }
        handle_ = nullptr;
        vtable_ = nullptr;
        if (dl_handle_) {
            ::dlclose(dl_handle_);
            dl_handle_ = nullptr;
        }
    }

    std::string id_;
    bool supports_overview_{false};
    int overview_order_{100};
    void *dl_handle_{nullptr};
    const PrismMcpProviderVTable *vtable_{nullptr};
    PrismMcpProviderHandle *handle_{nullptr};
    std::string load_error_;
};

bool CompareOverviewOrder(const IMcpProvider *a, const IMcpProvider *b) noexcept
{
    if (a->OverviewOrder() != b->OverviewOrder()) {
        return a->OverviewOrder() < b->OverviewOrder();
    }
    return a->Id() < b->Id();
}

} // namespace

GatewayRouter::GatewayRouter(const GatewayManifest &manifest, const nlohmann::json &runtime_config)
    : manifest_(manifest),
      agent_app_id_(
          GetJsonString(runtime_config, kConfigKeyAppId).value_or(PRISM_MCP_DEFAULT_APP_ID))
{
    for (const auto &pkg : manifest_.Providers()) {
        std::unique_ptr<IMcpProvider> instance;
        if (pkg.transport == ProviderTransportKind::Uds) {
            instance = std::make_unique<UdsMcpProvider>(pkg, runtime_config);
        } else {
            auto plugin = std::make_unique<PluginMcpProvider>(pkg, runtime_config);
            if (!plugin->Loaded()) {
                std::cerr << PRISM_MCP_SERVER_NAME << ": failed loading provider '"
                          << pkg.manifest.id << "': " << plugin->LoadError() << '\n';
            }
            instance = std::move(plugin);
        }

        provider_by_id_.emplace(pkg.manifest.id, instance.get());
        providers_.push_back(std::move(instance));
    }
}

GatewayRouter::~GatewayRouter() = default;

McpToolResult GatewayRouter::Execute(std::string_view tool_name, const nlohmann::json &arguments)
{
    if (tool_name == PRISM_MCP_BUILTIN_READ_GUIDE) {
        return ExecuteReadGuide(arguments);
    }

    if (tool_name == PRISM_MCP_BUILTIN_GET_OVERVIEW) {
        return ExecuteOverview();
    }

    const auto *tool = manifest_.FindTool(tool_name);
    if (!tool) {
        return BuildError(tool_name, PRISM_MCP_ERR_UNKNOWN_TOOL, std::string(tool_name));
    }

    const auto provider_it = provider_by_id_.find(tool->provider_id);
    if (provider_it == provider_by_id_.end() || !provider_it->second) {
        return BuildError(tool_name, PRISM_MCP_ERR_UNAVAILABLE,
                          "Provider '" + tool->provider_id + "' is not loaded");
    }

    ProviderInvokeReplyDto raw = provider_it->second->Invoke(tool_name, arguments);
    return FormatProviderReply(tool_name, &tool->spec, std::move(raw));
}

McpToolResult GatewayRouter::ExecuteReadGuide(const nlohmann::json &arguments)
{
    const std::string topic =
        GetJsonString(arguments, "topic").value_or(PRISM_MCP_DEFAULT_GUIDE_TOPIC);
    const auto *res = manifest_.FindGuideByTopic(topic);
    if (!res) {
        return BuildError(PRISM_MCP_BUILTIN_READ_GUIDE, PRISM_MCP_ERR_INVALID_ARGUMENT,
                          "Unknown guide topic '" + topic + "'");
    }

    const auto markdown = manifest_.ReadConfinedFile(res->base_dir, res->spec.file);
    if (!markdown) {
        return BuildError(PRISM_MCP_BUILTIN_READ_GUIDE, PRISM_MCP_ERR_NOT_FOUND,
                          "Guide file '" + res->spec.file + "' missing");
    }

    const GuideResultDto dto{topic, res->spec.uri, *markdown};
    ProviderInvokeReplyDto raw = MakeProviderOk(nlohmann::json(dto), true, {{"topic", topic}});
    const auto *tool = manifest_.FindTool(PRISM_MCP_BUILTIN_READ_GUIDE);
    return FormatProviderReply(PRISM_MCP_BUILTIN_READ_GUIDE, tool ? &tool->spec : nullptr,
                               std::move(raw));
}

McpToolResult GatewayRouter::ExecuteOverview()
{
    std::vector<IMcpProvider *> contributors;
    contributors.reserve(providers_.size());
    for (const auto &provider : providers_) {
        if (provider && provider->SupportsOverview()) {
            contributors.push_back(provider.get());
        }
    }
    std::sort(contributors.begin(), contributors.end(), CompareOverviewOrder);

    nlohmann::json combined = nlohmann::json::object();
    TemplateVars vars;
    bool any_ok = false;

    for (auto *provider : contributors) {
        const ProviderOverviewReplyDto part = provider->Overview();
        any_ok = any_ok || part.ok;
        if (part.fragment.is_object()) {
            for (const auto &[key, value] : part.fragment.items()) {
                combined[key] = value;
            }
        }
        for (const auto &[k, v] : part.summary_vars) {
            vars[k] = v;
        }
    }

    ProviderInvokeReplyDto raw = MakeProviderOk(std::move(combined), any_ok, std::move(vars));
    const auto *tool = manifest_.FindTool(PRISM_MCP_BUILTIN_GET_OVERVIEW);
    return FormatProviderReply(PRISM_MCP_BUILTIN_GET_OVERVIEW, tool ? &tool->spec : nullptr,
                               std::move(raw));
}

McpToolResult GatewayRouter::FormatProviderReply(std::string_view tool_name,
                                                 const ToolSpecDto *spec,
                                                 ProviderInvokeReplyDto &&raw)
{
    if (!raw.ok) {
        const std::string code =
            raw.error_code.empty() ? std::string(PRISM_MCP_ERR_INTERNAL_ERROR) : raw.error_code;
        return BuildError(tool_name, code, std::move(raw.error_detail),
                          std::move(raw.template_vars), std::move(raw.error_hint), raw.recoverable);
    }

    McpToolResult out;
    out.ok = true;
    out.action = std::string(tool_name);
    out.result = std::move(raw.result);
    out.verified = raw.verified;
    out.attachments = std::move(raw.attachments);

    if (!raw.summary.empty()) {
        out.summary = std::move(raw.summary);
    } else if (spec && !spec->summary_template.empty()) {
        out.summary = GatewayManifest::RenderTemplate(spec->summary_template, raw.template_vars);
    } else {
        out.summary = "Executed " + out.action + ".";
    }

    if (!raw.next_suggested_tools.empty()) {
        out.next_suggested_tools = std::move(raw.next_suggested_tools);
    } else if (spec) {
        out.next_suggested_tools.reserve(spec->next_suggested_tools.size());
        for (const auto &tmpl : spec->next_suggested_tools) {
            out.next_suggested_tools.push_back(
                GatewayManifest::RenderTemplate(tmpl, raw.template_vars));
        }
    }

    return out;
}

McpToolResult GatewayRouter::BuildError(std::string_view action, std::string_view code,
                                        std::string detail, TemplateVars vars,
                                        std::string fallback_hint, bool fallback_recoverable) const
{
    vars.emplace("detail", std::move(detail));
    vars.emplace("agent_app_id", agent_app_id_);

    McpErrorDetailDto err;
    err.code = std::string(code);

    if (const auto *tmpl = manifest_.FindErrorTemplate(code)) {
        err.message = GatewayManifest::RenderTemplate(tmpl->message_template, vars);
        err.fix_hint = GatewayManifest::RenderTemplate(tmpl->fix_hint_template, vars);
        err.recoverable = tmpl->recoverable;
    } else {
        err.message = vars["detail"];
        err.fix_hint = std::move(fallback_hint);
        err.recoverable = fallback_recoverable;
    }

    McpToolResult res;
    res.ok = false;
    res.action = std::string(action);
    res.summary = err.message;
    res.verified = false;
    res.error = std::move(err);
    return res;
}

} // namespace prism::mcp
