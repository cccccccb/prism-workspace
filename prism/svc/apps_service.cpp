#include "prism/protocols/apps_descriptor.hpp"
#include "prism/protocols/audio_descriptor.hpp"
#include "prism/protocols/media_descriptor.hpp"
#include "prism/protocols/net_descriptor.hpp"
#include "prism/svc/service_module.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace prism::svc {

namespace {

#define PRISM_APP_MANIFEST_FILENAME "manifest.json"
#define PRISM_STAGE_2_5_UNAVAILABLE_MSG                                                            \
    "Contract frozen in Stage 2.3.5; runtime engine scheduled for Stage 2.5"

struct ManifestSummaryDto {
    std::string app_id;
    std::string name;
    std::string version;
    std::vector<std::string> capabilities;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ManifestSummaryDto, app_id, name, version,
                                                capabilities)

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
        return true;
    } catch (...) {
        return false;
    }
}

class AppsService final : public IServiceModule {
public:
    explicit AppsService(std::vector<std::filesystem::path> app_roots)
        : app_roots_(std::move(app_roots))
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

    void HandleListInstalled(const ServiceCallContext &ctx)
    {
        proto::apps::ListInstalledReply reply;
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
                if (TryParseManifest(entry.path() / PRISM_APP_MANIFEST_FILENAME, app)) {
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

        ctx.ReplyError(Status::Unavailable,
                       "Direct daemon launch bridge delegates to prism-launcher session");
    }

    std::vector<std::filesystem::path> app_roots_;
};

} // namespace

std::unique_ptr<IServiceModule> CreateAppsService(std::vector<std::filesystem::path> app_roots)
{
    return std::make_unique<AppsService>(std::move(app_roots));
}

std::unique_ptr<IServiceModule> CreateNetStubService()
{
    return std::make_unique<StubServiceModule>(proto::net::MakeServiceDescriptor(false),
                                               PRISM_STAGE_2_5_UNAVAILABLE_MSG);
}

std::unique_ptr<IServiceModule> CreateAudioStubService()
{
    return std::make_unique<StubServiceModule>(proto::audio::MakeServiceDescriptor(false),
                                               PRISM_STAGE_2_5_UNAVAILABLE_MSG);
}

std::unique_ptr<IServiceModule> CreateMediaStubService()
{
    return std::make_unique<StubServiceModule>(proto::media::MakeServiceDescriptor(false),
                                               PRISM_STAGE_2_5_UNAVAILABLE_MSG);
}

} // namespace prism::svc
