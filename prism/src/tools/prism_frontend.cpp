#include "prism/runtime/frontend_composition.hpp"
#include "prism/sdk/package_frontend.hpp"
#include "prism/theme/compiler.hpp"
#include "prism/theme/motion_compiler.hpp"
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace prism;
using namespace runtime;

struct EntryReport {
    std::string role, path, digest;
    std::size_t source_bytes{};
};

struct Report {
    std::string kind, id;
    std::vector<EntryReport> entries;
    std::size_t critical{}, deferred{};
};

void to_json(nlohmann::json &json, const EntryReport &entry)
{
    json = nlohmann::json{{"role", entry.role},
                          {"path", entry.path},
                          {"digest", entry.digest},
                          {"source_bytes", entry.source_bytes}};
}

void to_json(nlohmann::json &json, const Report &report)
{
    json = nlohmann::json{{"scope", "cpu_frontend"},
                          {"kind", report.kind},
                          {"id", report.id},
                          {"implementation_digest", DigestHex(FrontendImplementationDigest())},
                          {"entries", report.entries},
                          {"critical", report.critical},
                          {"deferred", report.deferred}};
}

class PackageChecker {
public:
    Report Check(const std::filesystem::path &path)
    {
        const auto package = launch::LoadPackage(path);
        report_.kind = "application";
        report_.id = package.manifest.app_id;

        if (package.manifest.preview) {
            CheckStage(package, *package.manifest.preview, "preview");
        }
        CheckStage(package, package.manifest.master, "master");

        return std::move(report_);
    }

private:
    std::shared_ptr<TaskScheduler> scheduler_{std::make_shared<TaskScheduler>()};
    std::shared_ptr<TaskChannel> channel_{scheduler_->OpenChannel()};
    std::chrono::steady_clock::time_point deadline_{std::chrono::steady_clock::now() +
                                                    std::chrono::seconds(30)};
    std::uint64_t next_id_{1};
    std::size_t graph_bytes_{};
    Report report_;

    template <typename T> std::shared_ptr<const T> Execute(TaskRequest request)
    {
        if (channel_->Submit(std::move(request)) != TaskSubmitResult::Accepted) {
            throw std::runtime_error("Cannot queue frontend check");
        }

        while (std::chrono::steady_clock::now() < deadline_) {
            if (auto completion = channel_->TakeCompletion()) {
                if (completion->error) {
                    throw std::runtime_error(completion->error->message);
                }
                auto output = std::dynamic_pointer_cast<const T>(completion->output);
                if (!output) {
                    throw std::runtime_error("Invalid frontend check output");
                }
                if (output->Diagnostic()) {
                    throw LoadFailure(*output->Diagnostic());
                }
                return output;
            }

            pollfd fd{channel_->Fd(), POLLIN, 0};
            if (poll(&fd, 1, 50) < 0 && errno != EINTR) {
                throw std::runtime_error("Cannot wait for frontend check");
            }
        }
        channel_->Stop();
        throw std::runtime_error("Frontend check deadline exceeded");
    }

    std::shared_ptr<const FrontendTaskOutput> Publish(FrontendTaskRequest request)
    {
        request.id = next_id_++;
        auto output = Execute<FrontendTaskOutput>(MakeFrontendTask(std::move(request)));
        if (!output->Candidate()) {
            throw std::runtime_error("Missing frontend candidate");
        }
        graph_bytes_ += output->Candidate()->DslSourceBytes();
        if (graph_bytes_ > kMaxLoadSourceBytes) {
            throw std::runtime_error("Load graph exceeds source budget");
        }

        output = Execute<FrontendTaskOutput>(MakeFrontendPublicationTask(next_id_++, output));
        if (!output->IsPublished() || !output->Candidate()) {
            throw std::runtime_error("Missing frontend publication");
        }
        const auto &candidate = *output->Candidate();
        report_.entries.push_back({candidate.Source().component_id, candidate.Source().source_path,
                                   DigestHex(candidate.Digest()), candidate.SourceBytes()});
        return output;
    }

    std::shared_ptr<const FrontendTaskOutput>
    Entry(const FrontendTaskRequest &base, std::string role, std::string path, FrontendKind kind)
    {
        auto request = base;
        request.frontend.entry = {std::move(role), std::move(path)};
        request.frontend.kind = kind;
        request.frontend.expected_lock.reset();
        return Publish(std::move(request));
    }

    void CheckStage(const launch::AppPackage &package, const launch::PackageFrontend &stage,
                    std::string role)
    {
        graph_bytes_ = 0;
        const auto request = sdk::PackageFrontendRequest(package, stage, std::move(role));
        const auto entry = Publish(request);
        if (entry->Candidate()->Kind() == FrontendKind::View) {
            return;
        }

        const auto &definition = std::get<LoadDefinition>(entry->Candidate()->Payload());
        const auto layout =
            Entry(request, "layout", definition.layout_path.generic_string(), FrontendKind::Layout);
        std::vector<FrontendCompositionUnit> critical;
        for (const auto &unit : definition.components) {
            if (unit.phase == LoadPhase::Critical) {
                critical.push_back(
                    {unit.id, Entry(request, unit.id, unit.source_path.generic_string(),
                                    FrontendKind::View)});
                ++report_.critical;
            }
        }

        const auto composed = Execute<FrontendCompositionOutput>(MakeFrontendCompositionTask(
            {next_id_++, entry, layout, std::move(critical), package.root}));
        for (const auto &unit : definition.components) {
            if (unit.phase == LoadPhase::Deferred) {
                const auto view =
                    Entry(request, unit.id, unit.source_path.generic_string(), FrontendKind::View);
                Execute<FrontendRegionOutput>(
                    MakeFrontendRegionTask({next_id_++, composed, unit.id, view}));
                ++report_.deferred;
            }
        }
    }
};

std::filesystem::path Absolute(const char *value)
{
    return std::filesystem::absolute(value).lexically_normal();
}

Report CheckTheme(const char *root, const char *id, std::string_view scheme)
{
    const auto snapshot = theme::LoadTheme(Absolute(root), id, 0, scheme);
    return {"theme", snapshot.id, {}, 0, 0};
}

Report CheckMotion(const char *root, const char *id)
{
    const auto motion = theme::LoadMotion(Absolute(root), id);
    return {"motion", motion.id, {}, 0, 0};
}
} // namespace

int main(int argc, char **argv)
{
    try {
        std::optional<Report> report;
        if (argc == 3 && std::string_view(argv[1]) == "check-app") {
            report = PackageChecker().Check(Absolute(argv[2]));
        } else if ((argc == 4 || argc == 5) && std::string_view(argv[1]) == "check-theme") {
            report = CheckTheme(argv[2], argv[3], argc == 5 ? argv[4] : "dark");
        } else if (argc == 4 && std::string_view(argv[1]) == "check-motion") {
            report = CheckMotion(argv[2], argv[3]);
        } else {
            std::cerr << "Usage: prism-frontend check-app PACKAGE\n"
                         "       prism-frontend check-theme ROOT ID [dark|light]\n"
                         "       prism-frontend check-motion ROOT ID\n";
            return 2;
        }

        std::cout << nlohmann::json(*report).dump() << '\n';
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "prism-frontend: " << error.what() << '\n';
        return 1;
    }
}
