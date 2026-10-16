#pragma once

#include "prism/contracts/display_list.hpp"
#include <chrono>
#include <memory>
#include <span>

namespace prism::contracts {
class PaintCommandView;

// Borrows an already expanded immutable view. The view and source commands must
// outlive validation and must not move or mutate until it is complete/cancelled.
// Expansion is a separate structural check; construction here does not expand.
class PaintValidationWork {
public:
    explicit PaintValidationWork(const PaintCommandView &);
    PaintValidationWork(PaintCommandView &&) = delete;
    ~PaintValidationWork();
    PaintValidationWork(const PaintValidationWork &) = delete;
    PaintValidationWork &operator=(const PaintValidationWork &) = delete;
    bool Advance(std::size_t max_work, std::chrono::steady_clock::time_point deadline);
    bool Ready() const noexcept;
    std::size_t CompletedWork() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Backend-independent numeric, size and clip/transform structure validation.
// Throws std::invalid_argument with a structural diagnostic on invalid input.
// Font/image handle validity and registration belong to the resource owner.
void ValidateDisplayList(const DisplayList &list);
// The same numeric/structural contract for one locally balanced content range.
void ValidatePaintCommands(std::span<const DrawCommand> commands);
// Reuse a bounded structural expansion across validation and resource collection.
void ValidatePaintCommands(const PaintCommandView &commands);
} // namespace prism::contracts
