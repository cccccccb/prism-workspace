#pragma once

#include "prism/contracts/layout_snapshot.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prism::contracts {

inline constexpr std::size_t kMaxLayoutTemplates = 24;
inline constexpr std::size_t kMaxLayoutTemplateNodes = 23;

struct LayoutTemplateNode {
    bool is_split{false};
    LayoutArrangement axis{LayoutArrangement::Horizontal};
    double ratio{0.5};
    std::uint32_t first_child{0U};
    std::uint32_t second_child{0U};
    std::uint32_t slot_index{0U};

    bool operator==(const LayoutTemplateNode &) const = default;
};

struct LayoutTemplate {
    std::string id;
    std::string name;
    std::uint32_t slot_count{0U};
    std::vector<LayoutTemplateNode> nodes;

    bool operator==(const LayoutTemplate &) const = default;
};

struct LayoutTemplateSlotRect {
    std::uint32_t slot_index{0U};
    LogicalRect bounds{};

    bool operator==(const LayoutTemplateSlotRect &) const = default;
};

struct LayoutTemplateCatalog {
    std::vector<LayoutTemplate> templates;

    const LayoutTemplate *FindById(std::string_view id) const noexcept;
    bool operator==(const LayoutTemplateCatalog &) const = default;
};

bool ValidateLayoutTemplate(const LayoutTemplate &tmpl) noexcept;

// Computes normalized or scaled preview rectangles for every leaf slot in tmpl,
// sorted by ascending slot_index.
std::vector<LayoutTemplateSlotRect> ComputeLayoutTemplateSlots(const LayoutTemplate &tmpl,
                                                               LogicalRect area, double gap = 0.0);

} // namespace prism::contracts
