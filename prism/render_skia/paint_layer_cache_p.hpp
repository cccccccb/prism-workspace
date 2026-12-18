#pragma once
#include "paint_layer_plan_p.hpp"
#include "paint_replay_p.hpp"
#include "prepared_paint_p.hpp"
#include "prism/contracts/gpu_target.hpp"
#include "src/core/SkSpecialImage.h"
#include <atomic>
#include <list>
#include <map>
#include <memory>

class GrDirectContext;

namespace prism::render_skia::detail {
class PaintLayerCache final : public PaintLayerProvider {
public:
    explicit PaintLayerCache(PaintCacheOptions options);
    bool Enabled() const noexcept;
    void Prepare(const PreparedPaint &, const ResourceTable &, GrDirectContext &,
                 contracts::GpuTargetIdentity, int width, int height, int samples,
                 const contracts::DamageRegion &repair);
    std::optional<PaintLayerReplay> Draw(std::size_t, SkCanvas &) override;
    void Finish(GrDirectContext &) noexcept;
    void ReleaseTarget(contracts::GpuTargetIdentity);
    void Clear() noexcept;
    PaintCacheStats Stats() const noexcept;

private:
    struct Environment {
        contracts::GpuTargetIdentity target;
        int width{}, height{};
        std::uint64_t resources{};
        bool operator==(const Environment &) const = default;
    };

    struct Entry {
        contracts::PaintContentId id{};
        std::uint64_t revision{}, used{};
        Environment environment;
        std::weak_ptr<const contracts::PaintContent> source;
        std::vector<contracts::PaintScope> suffix;
        SkIRect bounds{};
        sk_sp<SkSpecialImage> image;
        SkISize backing{};
        std::size_t bytes{};
        bool retired{};
        std::shared_ptr<std::atomic<bool>> finished;
    };

    using Entries = std::list<Entry>;

    struct Prepared {
        Entries::iterator entry;
        PaintLayerCandidate candidate;
    };

    void Retire(Entries::iterator);
    void Collect(GrDirectContext &, const Environment &);
    bool Room(std::size_t bytes) const noexcept;
    Entries::iterator Find(const PaintLayerCandidate &, const Environment &);
    Entries::iterator Reserve(const PaintLayerCandidate &, const Environment &);
    void Capture(Prepared &, SkCanvas &);
    void CancelPending() noexcept;
    void UpdatePeak() noexcept;

    PaintCacheOptions options_;
    PaintCacheStats stats_;
    Entries entries_, retired_;
    std::map<std::size_t, Prepared> prepared_;
    std::map<std::size_t, SkRect> pending_opens_;
    std::map<std::size_t, Prepared> pending_;
    std::uint64_t frame_{};
    bool backing_contract_failed_{};
};
} // namespace prism::render_skia::detail
