#include "prism/sdk/package_frontend.hpp"
#include "prism/sdk/shared_frontend.hpp"
#include <chrono>
#include <fstream>
#include <functional>
#include <iostream>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <stdexcept>
#include <time.h>

// Diagnostic only: actual frontend task/publication APIs, sequentially admitted
// on one worker. These timings exclude Wayland, business, composition and UI
// installation. They are not a simulation of parallel application startup.
namespace {
using namespace prism;
using namespace runtime;
using Clock = std::chrono::steady_clock;

void Require(bool value, std::string_view detail)
{
    if (!value) {
        throw std::runtime_error(std::string(detail));
    }
}

std::uint64_t WallNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch())
        .count();
}

std::uint64_t CpuNs()
{
    timespec value{};
    Require(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value) == 0, "Thread CPU clock failed");
    return value.tv_sec * 1000000000ULL + value.tv_nsec;
}

struct Timing {
    std::uint64_t wall_ns{}, cpu_ns{};
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Timing, wall_ns, cpu_ns)

class Measure {
public:
    explicit Measure(Timing &timing) : timing_(timing), wall_(WallNs()), cpu_(CpuNs())
    {
    }

    ~Measure()
    {
        timing_.cpu_ns = CpuNs() - cpu_;
        timing_.wall_ns = WallNs() - wall_;
    }

private:
    Timing &timing_;
    std::uint64_t wall_, cpu_;
};

struct MeasuredWork {
    TaskWork work;
    Timing &timing;

    std::shared_ptr<const TaskOutput> operator()(std::stop_token stop) const
    {
        Measure measure(timing);
        return work(stop);
    }
};

struct Sample {
    std::size_t round{};
    std::string role, entry;
    Timing compile, publication;
    std::uint64_t index_setup_us{}, prepare_us{}, source_bytes{}, retained_bytes{};
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Sample, round, role, entry, compile, publication, index_setup_us,
                                   prepare_us, source_bytes, retained_bytes)

struct CatalogSample {
    Timing digest, empty_index;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(CatalogSample, digest, empty_index)

struct Report {
    bool passed{};
    std::string implementation, package, scope, catalog_digest;
    Timing catalog_first_access, catalog_first_digest;
    std::vector<CatalogSample> catalog;
    std::vector<Sample> samples;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Report, passed, implementation, package, scope, catalog_digest,
                                   catalog_first_access, catalog_first_digest, catalog, samples)

class Probe {
public:
    Probe() : budget_(SessionTaskBudget::Create()), scheduler_(budget_, 1)
    {
        channel_ = scheduler_.OpenChannel(128, 1, false);
    }

    std::shared_ptr<const FrontendTaskOutput> Execute(TaskRequest request, Timing &timing)
    {
        request.work = MeasuredWork{std::move(request.work), timing};
        Require(channel_->Submit(std::move(request)) == TaskSubmitResult::Accepted,
                "Frontend diagnostic task was not admitted");
        for (;;) {
            if (auto completion = channel_->TakeCompletion()) {
                Require(!completion->error, "Frontend diagnostic worker failed");
                auto output =
                    std::dynamic_pointer_cast<const FrontendTaskOutput>(completion->output);
                Require(output && output->Candidate(), output && output->Diagnostic()
                                                           ? output->Diagnostic()->message
                                                           : "Missing frontend candidate");
                return output;
            }
            pollfd source{channel_->Fd(), POLLIN, 0};
            Require(poll(&source, 1, 5000) == 1, "Frontend diagnostic completion timeout");
        }
    }

    void Run(FrontendTaskRequest request, std::size_t round, Report &report,
             std::optional<LoadDefinition> *definition = nullptr)
    {
        Sample sample;
        sample.round = round;
        sample.role = request.frontend.entry.role;
        sample.entry = request.frontend.entry.path;
        auto prepared = Execute(MakeFrontendTask(std::move(request)), sample.compile);
        sample.index_setup_us = prepared->Timings().read_us;
        sample.prepare_us = prepared->Timings().prepare_us;
        sample.source_bytes = prepared->Candidate()->SourceBytes();
        sample.retained_bytes = prepared->RetainedBytes();
        if (definition) {
            *definition = std::get<LoadDefinition>(prepared->Candidate()->Payload());
        }
        auto published = Execute(MakeFrontendPublicationTask(2, prepared), sample.publication);
        Require(published->IsPublished(), "Frontend diagnostic publication failed");
        report.samples.push_back(std::move(sample));
    }

    void Finish()
    {
        channel_->Stop();
        scheduler_.Stop();
        Require(budget_->Stats().leases == 0, "Frontend diagnostic leaked retained output");
    }

private:
    std::shared_ptr<SessionTaskBudget> budget_;
    TaskScheduler scheduler_;
    std::shared_ptr<TaskChannel> channel_;
};

void CatalogCosts(Report &report)
{
    CatalogLease catalog;
    {
        Measure measure(report.catalog_first_access);
        catalog = StandardDslCatalog();
    }
    ContentDigest digest;
    {
        Measure measure(report.catalog_first_digest);
        digest = CatalogContentDigest(*catalog);
    }
    report.catalog_digest = DigestHex(digest);

    for (std::size_t i = 0; i < 9; ++i) {
        CatalogSample sample;
        {
            Measure measure(sample.digest);
            Require(CatalogContentDigest(*catalog) == digest, "Immutable catalog digest changed");
        }
        {
            Measure measure(sample.empty_index);
            const auto index = ModuleIndexBuilder(catalog).Freeze();
            Require(bool(index), "Empty index failed");
        }
        report.catalog.push_back(sample);
    }
}

void PackageCosts(const std::filesystem::path &root, const std::filesystem::path &shared,
                  Report &report)
{
    const auto package = launch::LoadPackage(root);
    Probe probe;
    for (std::size_t round = 0; round < 3; ++round) {
        if (package.manifest.preview) {
            probe.Run(sdk::PackageFrontendRequest(package, *package.manifest.preview, "preview"),
                      round, report);
        }
        const auto master = sdk::PackageFrontendRequest(package, package.manifest.master, "master");
        std::optional<LoadDefinition> definition;
        probe.Run(master, round, report,
                  master.frontend.kind == FrontendKind::Loading ? &definition : nullptr);
        if (definition) {
            auto layout = master;
            layout.frontend.entry = {"layout", definition->layout_path.generic_string()};
            layout.frontend.kind = FrontendKind::Layout;
            probe.Run(std::move(layout), round, report);
            for (const auto &unit : definition->components) {
                auto component = master;
                component.frontend.entry = {unit.id, unit.source_path.generic_string()};
                component.frontend.kind = FrontendKind::View;
                probe.Run(std::move(component), round, report);
            }
        }
        probe.Run(sdk::SharedPanelFrontendRequest(shared, sdk::SharedPanel::Feedback), round,
                  report);
    }
    probe.Finish();
}
} // namespace

int main(int argc, char **argv)
{
    try {
        Require(argc == 4, "Usage: frontend_cost_probe PACKAGE SYSTEM_UI OUTPUT_JSON");
        Report report;
        report.implementation = DigestHex(FrontendImplementationDigest());
        report.package = argv[1];
        report.scope = "Sequential admitted CPU task/publication diagnostics; OS caches retained; "
                       "timings report wall time and current-thread CPU separately; first catalog "
                       "digest precedes 9 repeated digest/index pairs; "
                       "index setup includes catalog digest; prepare includes closure I/O/hash; "
                       "no composition, UI, business, Wayland or GPU timing";
        CatalogCosts(report);
        PackageCosts(argv[1], argv[2], report);
        report.passed = true;
        std::ofstream output(argv[3]);
        output << nlohmann::json(report).dump(2) << '\n';
        Require(output.good(), "Cannot write frontend diagnostic report");
        std::cout << "Frontend CPU cost diagnostics passed: " << report.samples.size()
                  << " units, 9 catalog pairs\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
