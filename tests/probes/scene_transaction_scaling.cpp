#include "../support/region_transactions.hpp"
#include "prism/runtime/region_transaction.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <stdexcept>
#include <string>
#include <time.h>
#include <vector>

namespace allocation_probe {
thread_local bool enabled{};
thread_local std::uint64_t allocations{}, bytes{}, frees{};

void *Allocate(std::size_t size, std::size_t alignment = 0)
{
    void *result{};
    if (alignment) {
        if (posix_memalign(&result, alignment, std::max(size, std::size_t{1})) != 0) {
            throw std::bad_alloc();
        }
    } else {
        result = std::malloc(std::max(size, std::size_t{1}));
        if (!result) {
            throw std::bad_alloc();
        }
    }
    if (enabled) {
        ++allocations;
        bytes += size;
    }
    return result;
}

void Free(void *pointer) noexcept
{
    if (pointer && enabled) {
        ++frees;
    }
    std::free(pointer);
}
} // namespace allocation_probe

void *operator new(std::size_t size)
{
    return allocation_probe::Allocate(size);
}

void *operator new[](std::size_t size)
{
    return allocation_probe::Allocate(size);
}

void *operator new(std::size_t size, std::align_val_t alignment)
{
    return allocation_probe::Allocate(size, static_cast<std::size_t>(alignment));
}

void *operator new[](std::size_t size, std::align_val_t alignment)
{
    return allocation_probe::Allocate(size, static_cast<std::size_t>(alignment));
}

void operator delete(void *p) noexcept
{
    allocation_probe::Free(p);
}

void operator delete[](void *p) noexcept
{
    allocation_probe::Free(p);
}

void operator delete(void *p, std::size_t) noexcept
{
    allocation_probe::Free(p);
}

void operator delete[](void *p, std::size_t) noexcept
{
    allocation_probe::Free(p);
}

void operator delete(void *p, std::align_val_t) noexcept
{
    allocation_probe::Free(p);
}

void operator delete[](void *p, std::align_val_t) noexcept
{
    allocation_probe::Free(p);
}

void operator delete(void *p, std::size_t, std::align_val_t) noexcept
{
    allocation_probe::Free(p);
}

void operator delete[](void *p, std::size_t, std::align_val_t) noexcept
{
    allocation_probe::Free(p);
}

namespace {
using namespace prism;
using namespace prism::runtime;
using Clock = std::chrono::steady_clock;
constexpr auto budget = std::chrono::milliseconds(1);

std::uint64_t Now(clockid_t clock)
{
    timespec value{};
    if (clock_gettime(clock, &value) != 0) {
        throw std::runtime_error("clock_gettime failed");
    }
    return static_cast<std::uint64_t>(value.tv_sec) * 1000000000 + value.tv_nsec;
}

struct Metric {
    std::uint64_t cpu_ns{}, wall_ns{}, allocations{}, bytes{}, frees{};
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Metric, cpu_ns, wall_ns, allocations, bytes, frees)

class Measurement {
public:
    Measurement()
        : cpu_(Now(CLOCK_THREAD_CPUTIME_ID)), wall_(Now(CLOCK_MONOTONIC)),
          allocations_(allocation_probe::allocations), bytes_(allocation_probe::bytes),
          frees_(allocation_probe::frees)
    {
        allocation_probe::enabled = true;
    }

    ~Measurement()
    {
        allocation_probe::enabled = false;
    }

    Metric Finish()
    {
        allocation_probe::enabled = false;
        return {Now(CLOCK_THREAD_CPUTIME_ID) - cpu_, Now(CLOCK_MONOTONIC) - wall_,
                allocation_probe::allocations - allocations_, allocation_probe::bytes - bytes_,
                allocation_probe::frees - frees_};
    }

private:
    std::uint64_t cpu_, wall_, allocations_, bytes_, frees_;
};

void Add(Metric &target, const Metric &value)
{
    target.cpu_ns += value.cpu_ns;
    target.wall_ns += value.wall_ns;
    target.allocations += value.allocations;
    target.bytes += value.bytes;
    target.frees += value.frees;
}

ShapedText Shape(std::string_view text, double size)
{
    ShapedText result;
    result.width = text.size() * size / 2;
    result.height = size;
    return result;
}

Blueprint Leaf(std::size_t index, bool rich)
{
    Blueprint node;
    node.properties = {{DslProperty::Width, 32.0},
                       {DslProperty::Height, 32.0},
                       {DslProperty::Background, contracts::Color{20, 40, 60, 255}}};
    if (rich) {
        node.properties.insert(node.properties.end(),
                               {{DslProperty::BorderWidth, 1.0},
                                {DslProperty::BorderColor, contracts::Color{70, 80, 90, 255}},
                                {DslProperty::Radius, 2.0},
                                {DslProperty::Padding, 1.0}});
        node.bindings = {{"color-" + std::to_string(index), DslProperty::Background}};
    }
    return node;
}

Blueprint Layout(std::size_t retained, bool rich)
{
    Blueprint root;
    root.children.reserve(retained + 1);
    for (std::size_t index = 0; index < retained; ++index) {
        root.children.push_back(Leaf(index, rich));
    }
    Blueprint slot;
    slot.region = "replacement";
    slot.children.push_back(Leaf(retained, rich));
    root.children.push_back(std::move(slot));
    return root;
}

struct Row {
    std::size_t retained{}, replacement{}, batch{}, repetition{}, constructed{}, steps{},
        overruns{};
    bool rich{}, cancel{};
    Metric freeze, advance, peak_step, last_step, layout, commit, discard;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Row, retained, replacement, batch, repetition, constructed,
                                   steps, overruns, rich, cancel, freeze, advance, peak_step,
                                   last_step, layout, commit, discard)

Row Run(std::size_t retained, std::size_t replacement, std::size_t batch, bool rich, bool cancel,
        std::size_t repetition)
{
    Scene scene(Layout(retained, rich), Shape);
    if (!scene.SetViewport({1024, 768}) || !scene.Build({1})) {
        throw std::runtime_error("Source scene unavailable");
    }
    scene.AcknowledgeComposite();
    RegionUpdate update;
    update.region = "replacement";
    for (std::size_t i = 0; i < replacement; ++i) {
        update.content.children.push_back(Leaf(retained + i + 1, rich));
    }
    Row row;
    row.retained = retained;
    row.replacement = replacement;
    row.batch = batch;
    row.rich = rich;
    row.cancel = cancel;
    row.repetition = repetition;
    std::unique_ptr<PreparedRegionTransaction> prepared;
    {
        Measurement measurement;
        prepared = scene.PrepareRegions(std::span(&update, 1), {}, true);
        row.freeze = measurement.Finish();
    }
    while (!prepared->Ready()) {
        if (++row.steps > 100000) {
            throw std::runtime_error("Preparation failed to progress");
        }
        Measurement measurement;
        scene.AdvanceRegions(*prepared, batch, Clock::now() + budget);
        const auto step = measurement.Finish();
        Add(row.advance, step);
        if (step.wall_ns > row.peak_step.wall_ns) {
            row.peak_step = step;
        }
        row.last_step = step;
        row.overruns += step.wall_ns > 1000000;
    }
    row.constructed = prepared->ConstructedNodes();
    if (row.constructed != retained + replacement + 3) {
        throw std::runtime_error("Unexpected candidate topology");
    }
    if (cancel) {
        Measurement measurement;
        prepared.reset();
        row.discard = measurement.Finish();
        if (scene.RegionMounted("replacement")) {
            throw std::runtime_error("Cancelled candidate changed live scene");
        }
        return row;
    }
    {
        Measurement measurement;
        if (!prism::tests::PrepareLayoutForTest(*prepared, scene, {})) {
            throw std::runtime_error("Candidate layout failed");
        }
        row.layout = measurement.Finish();
    }
    {
        Measurement measurement;
        if (!prism::tests::CommitRegionsForTest(scene, *prepared, {})) {
            throw std::runtime_error("Candidate commit failed");
        }
        row.commit = measurement.Finish();
    }
    if (!prepared->Consumed() || !scene.RegionMounted("replacement")) {
        throw std::runtime_error("Missing committed topology");
    }
    return row;
}

struct Report {
    std::string scope{"CPU-only synthetic Scene transaction scaling; no GPU or input latency"};
    std::string allocation_scope{"C++ new/delete calls during measured stages, not all malloc/RSS"};
    std::uint64_t budget_ns{1000000};
    Metric timer_overhead;
    std::vector<Row> rows;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Report, scope, allocation_scope, budget_ns, timer_overhead, rows)
} // namespace

int main()
{
    try {
        Report report;
        report.rows.reserve(102);
        for (unsigned i = 0; i < 100; ++i) {
            Measurement measurement;
            Add(report.timer_overhead, measurement.Finish());
        }
        for (const auto retained : {64u, 256u, 1024u, 4096u}) {
            for (const auto replacement : {1u, 32u}) {
                for (const bool rich : {false, true}) {
                    for (const bool cancel : {false, true}) {
                        for (unsigned repeat = 0; repeat < 3; ++repeat) {
                            report.rows.push_back(
                                Run(retained, replacement, 32, rich, cancel, repeat));
                        }
                    }
                }
            }
        }
        for (const auto batch : {8u, 128u}) {
            for (unsigned repeat = 0; repeat < 3; ++repeat) {
                report.rows.push_back(Run(4096, 1, batch, true, false, repeat));
            }
        }
        const auto output = nlohmann::json(report).dump(2);
        std::puts(output.c_str());
        return 0;
    } catch (const std::exception &error) {
        allocation_probe::enabled = false;
        std::fprintf(stderr, "Transaction scaling probe: %s\n", error.what());
        return 1;
    }
}
