#include "prism/protocols/apps_descriptor.hpp"
#include "prism/protocols/launcher.hpp"
#include "prism/svc/service_module.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace prism::svc {

namespace {

#define PRISM_APP_MANIFEST_FILENAME "manifest.json"

struct ManifestSummaryDto {
    std::string app_id;
    std::string name;
    std::string version;
    std::vector<std::string> capabilities;
    std::string icon;
    std::string accent;
    bool hidden{false};
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ManifestSummaryDto, app_id, name, version,
                                                capabilities, icon, accent, hidden)

static bool TryParseManifest(const std::filesystem::path &manifest_path,
                             proto::apps::InstalledApp &out)
{
    std::ifstream in(manifest_path);
    if (!in.is_open()) {
        return false;
    }

    const auto parsed = nlohmann::json::parse(in, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return false;
    }

    try {
        const auto summary = parsed.get<ManifestSummaryDto>();
        if (summary.app_id.empty()) {
            return false;
        }

        out.app_id = summary.app_id;
        out.name = summary.name.empty() ? summary.app_id : summary.name;
        out.version = summary.version;
        out.has_lumen_ui = parsed.contains("ui");
        out.capabilities = summary.capabilities;
        out.icon = summary.icon;
        out.accent = summary.accent;
        out.hidden = summary.hidden;
        return true;
    } catch (...) {
        return false;
    }
}

class AppsService final : public IServiceModule {
public:
    AppsService(std::vector<std::filesystem::path> app_roots, InternalForwarder forwarder)
        : app_roots_(std::move(app_roots)), forwarder_(std::move(forwarder))
    {
    }

    ServiceDescriptor Descriptor() const noexcept override
    {
        return proto::apps::kServiceDescriptor;
    }

    void HandleCall(const ServiceCallContext &ctx) override
    {
        using Method = proto::apps::Method;
        static constexpr std::array<std::pair<Method, MethodHandler>, 2> kHandlers = {{
            {Method::ListInstalled, &AppsService::HandleListInstalled},
            {Method::Launch, &AppsService::HandleLaunch},
        }};

        const auto method = static_cast<Method>(ctx.method_id);
        for (const auto &[key, handler] : kHandlers) {
            if (key == method) {
                (this->*handler)(ctx);
                return;
            }
        }

        ctx.ReplyError(Status::NotFound, "Unknown apps method");
    }

private:
    using MethodHandler = void (AppsService::*)(const ServiceCallContext &);

    bool IsInstalled(std::string_view app_id) const
    {
        for (const auto &root : app_roots_) {
            std::error_code ec;
            if (!std::filesystem::is_directory(root, ec)) {
                continue;
            }
            for (const auto &entry : std::filesystem::directory_iterator(root, ec)) {
                if (!entry.is_directory(ec)) {
                    continue;
                }
                proto::apps::InstalledApp app;
                if (TryParseManifest(entry.path() / PRISM_APP_MANIFEST_FILENAME, app) &&
                    app.app_id == app_id) {
                    return true;
                }
            }
        }
        return false;
    }

    void HandleListInstalled(const ServiceCallContext &ctx)
    {
        proto::apps::ListInstalledReply reply;
        std::set<std::string> seen_ids;
        for (const auto &root : app_roots_) {
            std::error_code ec;
            if (!std::filesystem::is_directory(root, ec)) {
                continue;
            }

            for (const auto &entry : std::filesystem::directory_iterator(root, ec)) {
                if (!entry.is_directory(ec)) {
                    continue;
                }

                proto::apps::InstalledApp app;
                if (TryParseManifest(entry.path() / PRISM_APP_MANIFEST_FILENAME, app) &&
                    seen_ids.insert(app.app_id).second) {
                    reply.apps.push_back(std::move(app));
                }
            }
        }

        std::sort(reply.apps.begin(), reply.apps.end(),
                  [](const proto::apps::InstalledApp &a, const proto::apps::InstalledApp &b) {
                      return a.app_id < b.app_id;
                  });
        ctx.ReplyDto(reply);
    }

    void HandleLaunch(const ServiceCallContext &ctx)
    {
        proto::apps::Launch req;
        if (!proto::DecodeDto(ctx.payload, req) || req.app_id.empty()) {
            ctx.ReplyError(Status::InvalidArgument, "app_id is required");
            return;
        }

        if (!IsInstalled(req.app_id)) {
            ctx.ReplyError(Status::NotFound, "Application '" + req.app_id + "' is not installed");
            return;
        }

        const proto::launcher::LaunchApp forwarded{req.app_id};
        const auto encoded = proto::EncodeDto(forwarded);
        if (!forwarder_ ||
            !forwarder_(ctx, proto::launcher::kServiceId,
                        static_cast<std::uint32_t>(proto::launcher::Method::LaunchApp), encoded)) {
            ctx.ReplyError(Status::Unavailable, "prism-launcher dynamic service is not online");
        }
    }

    std::vector<std::filesystem::path> app_roots_;
    InternalForwarder forwarder_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateAppsService(std::vector<std::filesystem::path> app_roots,
                                                  InternalForwarder forwarder)
{
    return std::make_unique<AppsService>(std::move(app_roots), std::move(forwarder));
}

} // namespace prism::svc
