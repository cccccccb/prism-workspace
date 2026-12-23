#pragma once
#include "prism/runtime/scene.hpp"
#include <memory>
#include <utility>

namespace prism::runtime {
// Geometry is owner-local (scrolling can translate it). Shaping results are
// immutable once cached and may be shared by live and candidate nodes.
class NodeLayoutState {
public:
    contracts::LogicalRect bounds{};
    contracts::LogicalSize measured_size{};
    double scroll_offset{}, scroll_content_height{};

    const ShapedText &Shape() const noexcept
    {
        static const ShapedText empty;
        return shaped_ ? *shaped_ : empty;
    }

    void SetShape(const ShapedText &shape)
    {
        if (Shape() == shape) {
            return;
        }
        if (shape.Empty() && shape.width == 0 && shape.height == 0) {
            shaped_.reset();
        } else {
            shaped_ = std::make_shared<const ShapedText>(shape);
        }
    }

    bool SameAs(const NodeLayoutState &other) const noexcept
    {
        return bounds == other.bounds && measured_size == other.measured_size &&
               scroll_offset == other.scroll_offset &&
               scroll_content_height == other.scroll_content_height && shaped_ == other.shaped_;
    }

    void Swap(NodeLayoutState &other) noexcept
    {
        std::swap(bounds, other.bounds);
        std::swap(measured_size, other.measured_size);
        std::swap(scroll_offset, other.scroll_offset);
        std::swap(scroll_content_height, other.scroll_content_height);
        shaped_.swap(other.shaped_);
    }

private:
    std::shared_ptr<const ShapedText> shaped_;
};
} // namespace prism::runtime
