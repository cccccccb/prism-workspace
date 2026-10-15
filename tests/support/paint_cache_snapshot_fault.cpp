#include "paint_cache_snapshot_fault.hpp"
#include "src/core/SkSpecialImage.h"
#include "src/gpu/ganesh/image/SkSpecialImage_Ganesh.h"
#include <atomic>
#include <utility>

namespace prism::tests::paint_cache_fault {
namespace {
std::atomic<bool> armed{};
std::atomic<std::size_t> failures{};
} // namespace

void ArmNextFailure() noexcept
{
    failures = 0;
    armed = true;
}

void Disarm() noexcept
{
    armed = false;
}

std::size_t Failures() noexcept
{
    return failures.load();
}

bool Reject() noexcept
{
    if (armed.exchange(false)) {
        ++failures;
        return true;
    }
    return false;
}
} // namespace prism::tests::paint_cache_fault

#define SNAPSHOT_SYMBOL                                                                            \
    "_ZN15SkSpecialImages19MakeDeferredFromGpuEP18GrRecordingContextRK7SkIRectj18GrSurfaceProxyVi" \
    "ew"                                                                                           \
    "RK11GrColorInfoRK14SkSurfaceProps"

extern "C" sk_sp<SkSpecialImage>
RealSnapshot(GrRecordingContext *, const SkIRect &, std::uint32_t, GrSurfaceProxyView,
             const GrColorInfo &, const SkSurfaceProps &) asm("__real_" SNAPSHOT_SYMBOL);
extern "C" sk_sp<SkSpecialImage>
WrappedSnapshot(GrRecordingContext *, const SkIRect &, std::uint32_t, GrSurfaceProxyView,
                const GrColorInfo &, const SkSurfaceProps &) asm("__wrap_" SNAPSHOT_SYMBOL);

extern "C" sk_sp<SkSpecialImage> WrappedSnapshot(GrRecordingContext *context, const SkIRect &subset,
                                                 std::uint32_t unique_id, GrSurfaceProxyView view,
                                                 const GrColorInfo &color,
                                                 const SkSurfaceProps &properties)
{
    if (prism::tests::paint_cache_fault::Reject()) {
        return nullptr;
    }
    return RealSnapshot(context, subset, unique_id, std::move(view), color, properties);
}
