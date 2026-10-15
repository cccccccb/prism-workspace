#pragma once
#include <cstddef>

namespace prism::tests::paint_cache_fault {
// Null one cache snapshot; the subsequent native restore forwards normally.
// The pinned Skia factory wrap is linked only into paint_layer_cache_test.
void ArmNextFailure() noexcept;
void Disarm() noexcept;
std::size_t Failures() noexcept;
} // namespace prism::tests::paint_cache_fault
