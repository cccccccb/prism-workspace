#pragma once

#include "prism/protocols/dialog.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace prism::portal {

struct DialogSize {
    int width{420};
    int height{188};
};

struct DialogFieldItem {
    std::int64_t key{0};
    std::string id;
    std::string label;
    std::string placeholder;
    std::string value;
    bool is_checkbox{false};
    bool is_password{false};
    bool required{false};
    bool checked{false};
    bool has_error{false};
    double row_height{36.0};
};

enum class DialogButtonVariant : std::uint8_t {
    Secondary = 0,
    Primary = 1,
    DangerSolid = 2,
    DangerSubtle = 3,
    Disabled = 4,
};

struct DialogActionItem {
    std::int64_t key{0};
    std::string id;
    std::string label;
    proto::dialog::ActionRole role{proto::dialog::ActionRole::Secondary};
    DialogButtonVariant base_variant{DialogButtonVariant::Secondary};
    double width{88.0};
    bool is_default{false};
    bool is_cancel{false};
};

struct DialogCompletion {
    std::uint64_t dispatch_id{0};
    bool dismissed{true};
    std::string action_id;
    std::unordered_map<std::string, std::string> field_values;
    std::unordered_map<std::string, bool> checkbox_values;
};

class DialogModel {
public:
    explicit DialogModel(const proto::dialog::DispatchEvent &event);

    const std::string &Title() const noexcept
    {
        return title_;
    }

    const std::string &Message() const noexcept
    {
        return message_;
    }

    const std::string &Detail() const noexcept
    {
        return detail_;
    }

    std::uint8_t Tone() const noexcept
    {
        return tone_;
    }

    const std::string &IconName() const noexcept
    {
        return icon_name_;
    }

    bool DismissOnEscape() const noexcept
    {
        return dismiss_on_escape_;
    }

    const std::vector<DialogFieldItem> &Fields() const noexcept
    {
        return fields_;
    }

    const std::vector<DialogActionItem> &LeftActions() const noexcept
    {
        return left_actions_;
    }

    const std::vector<DialogActionItem> &RightActions() const noexcept
    {
        return right_actions_;
    }

    double HeaderHeight() const noexcept;
    double DetailHeight() const noexcept;
    double RightActionsWidth() const noexcept;

    bool CanSubmit() const noexcept;
    DialogSize RecommendedSize() const noexcept;
    DialogButtonVariant EffectiveVariant(const DialogActionItem &item) const noexcept;
    bool IsActionEnabled(const DialogActionItem &item) const noexcept;

    bool EditField(std::int64_t field_key, std::string_view text);
    bool ToggleCheckbox(std::int64_t field_key);
    bool ValidateRequiredFields();

    const DialogActionItem *FindAction(std::int64_t action_key) const noexcept;
    std::optional<std::string> DefaultActionId() const;
    std::optional<std::string> CancelActionId() const;
    DialogCompletion BuildCompletion(std::uint64_t dispatch_id, bool dismissed,
                                     std::string action_id) const;

private:
    std::string title_;
    std::string message_;
    std::string detail_;
    std::uint8_t tone_{0};
    std::string icon_name_;
    bool dismiss_on_escape_{true};
    std::vector<DialogFieldItem> fields_;
    std::vector<DialogActionItem> left_actions_;
    std::vector<DialogActionItem> right_actions_;
};

} // namespace prism::portal
