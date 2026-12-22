#include "dialog_model.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace prism::portal {

namespace {

constexpr int kStandardDialogWidth = 420;
constexpr int kFormDialogWidth = 440;
constexpr int kMinDialogHeight = 176;
constexpr int kMaxDialogHeight = 540;

std::string DefaultIconForTone(proto::dialog::Tone tone)
{
    static constexpr std::array<std::pair<proto::dialog::Tone, std::string_view>, 4> kToneIcons = {{
        {proto::dialog::Tone::Neutral, ""},
        {proto::dialog::Tone::Info, "info"},
        {proto::dialog::Tone::Warning, "warning"},
        {proto::dialog::Tone::Danger, "error"},
    }};

    for (const auto &[key, name] : kToneIcons) {
        if (key == tone) {
            return std::string(name);
        }
    }
    return {};
}

std::size_t EstimateWrappedLines(std::string_view text, std::size_t chars_per_line) noexcept
{
    if (text.empty() || chars_per_line == 0U) {
        return 0U;
    }

    std::size_t lines = 0U;
    std::size_t pos = 0U;
    while (pos <= text.size()) {
        const std::size_t nl = text.find('\n', pos);
        const std::size_t seg_len =
            (nl == std::string_view::npos) ? (text.size() - pos) : (nl - pos);
        const std::size_t seg_lines =
            seg_len == 0U ? 1U : ((seg_len + chars_per_line - 1U) / chars_per_line);
        lines += seg_lines;
        if (nl == std::string_view::npos) {
            break;
        }
        pos = nl + 1U;
    }
    return lines;
}

double EstimateButtonWidth(std::string_view label) noexcept
{
    const double raw = 34.0 + static_cast<double>(label.size()) * 7.5;
    return std::clamp(std::ceil(raw), 78.0, 172.0);
}

bool HasPrimaryAction(const std::vector<proto::dialog::DialogAction> &actions) noexcept
{
    return std::any_of(actions.begin(), actions.end(), [](const proto::dialog::DialogAction &act) {
        return act.role == static_cast<std::uint8_t>(proto::dialog::ActionRole::Primary);
    });
}

bool IsBlankText(std::string_view text) noexcept
{
    return std::all_of(text.begin(), text.end(), [](unsigned char ch) {
        return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
    });
}

} // namespace

DialogModel::DialogModel(const proto::dialog::DispatchEvent &event)
    : title_(event.request.title.empty() ? std::string("Confirm") : event.request.title),
      message_(event.request.message), detail_(event.request.detail), tone_(event.request.tone),
      dismiss_on_escape_(event.request.dismiss_on_escape)
{
    if (!event.request.icon.empty()) {
        icon_name_ = event.request.icon;
    } else {
        icon_name_ = DefaultIconForTone(static_cast<proto::dialog::Tone>(tone_));
    }

    fields_.reserve(event.request.fields.size());
    std::int64_t next_field_key = 1;
    for (const auto &src : event.request.fields) {
        DialogFieldItem item;
        item.key = next_field_key++;
        item.id = src.id;
        item.label = src.label;
        item.is_checkbox =
            src.kind == static_cast<std::uint8_t>(proto::dialog::FieldKind::Checkbox);
        item.is_password =
            src.kind == static_cast<std::uint8_t>(proto::dialog::FieldKind::Password);
        item.placeholder =
            src.placeholder.empty() && item.is_password ? std::string("Password") : src.placeholder;
        item.value = src.initial_value;
        item.required = src.required;
        item.checked = src.checked;
        item.row_height = item.is_checkbox ? 30.0 : (item.label.empty() ? 36.0 : 59.0);
        fields_.push_back(std::move(item));
    }

    const bool has_primary = HasPrimaryAction(event.request.actions);
    std::int64_t next_action_key = 1;
    std::vector<DialogActionItem> right_secondary;
    std::vector<DialogActionItem> right_emphasis;

    for (const auto &src : event.request.actions) {
        DialogActionItem item;
        item.key = next_action_key++;
        item.id = src.id;
        item.label = src.label;
        item.role = static_cast<proto::dialog::ActionRole>(src.role);
        item.width = EstimateButtonWidth(src.label);
        item.is_default = src.is_default;
        item.is_cancel = src.is_cancel;

        if (item.role == proto::dialog::ActionRole::Destructive && has_primary) {
            item.base_variant = DialogButtonVariant::DangerSubtle;
            left_actions_.push_back(std::move(item));
        } else if (item.role == proto::dialog::ActionRole::Destructive) {
            item.base_variant = DialogButtonVariant::DangerSolid;
            right_emphasis.push_back(std::move(item));
        } else if (item.role == proto::dialog::ActionRole::Primary) {
            item.base_variant = DialogButtonVariant::Primary;
            right_emphasis.push_back(std::move(item));
        } else {
            item.base_variant = DialogButtonVariant::Secondary;
            right_secondary.push_back(std::move(item));
        }
    }

    right_actions_.reserve(right_secondary.size() + right_emphasis.size());
    for (auto &item : right_secondary) {
        right_actions_.push_back(std::move(item));
    }
    for (auto &item : right_emphasis) {
        right_actions_.push_back(std::move(item));
    }

    if (left_actions_.empty() && right_actions_.empty()) {
        DialogActionItem ok;
        ok.key = next_action_key++;
        ok.id = "ok";
        ok.label = "OK";
        ok.role = proto::dialog::ActionRole::Primary;
        ok.base_variant = DialogButtonVariant::Primary;
        ok.width = EstimateButtonWidth(ok.label);
        ok.is_default = true;
        ok.is_cancel = true;
        right_actions_.push_back(std::move(ok));
    }
}

bool DialogModel::CanSubmit() const noexcept
{
    for (const auto &field : fields_) {
        if (!field.is_checkbox && field.required && IsBlankText(field.value)) {
            return false;
        }
    }
    return true;
}

double DialogModel::RightActionsWidth() const noexcept
{
    if (right_actions_.empty()) {
        return 0.0;
    }
    double total = 8.0 * static_cast<double>(right_actions_.size() - 1U);
    for (const auto &item : right_actions_) {
        total += item.width;
    }
    return total;
}

bool DialogModel::IsActionEnabled(const DialogActionItem &item) const noexcept
{
    if (item.is_default && !item.is_cancel && !CanSubmit()) {
        return false;
    }
    return true;
}

DialogButtonVariant DialogModel::EffectiveVariant(const DialogActionItem &item) const noexcept
{
    if (!IsActionEnabled(item)) {
        return DialogButtonVariant::Disabled;
    }
    return item.base_variant;
}

double DialogModel::HeaderHeight() const noexcept
{
    const bool has_icon = !icon_name_.empty();
    const std::size_t title_cpl = has_icon ? 28U : 36U;
    const std::size_t msg_cpl = has_icon ? 38U : 48U;

    const int title_h =
        std::max<int>(22, static_cast<int>(EstimateWrappedLines(title_, title_cpl)) * 22);
    const int msg_h =
        message_.empty() ? 0 : (6 + static_cast<int>(EstimateWrappedLines(message_, msg_cpl)) * 20);
    return static_cast<double>(std::max(has_icon ? 38 : 0, title_h + msg_h));
}

double DialogModel::DetailHeight() const noexcept
{
    if (detail_.empty()) {
        return 0.0;
    }
    const int detail_lines = static_cast<int>(EstimateWrappedLines(detail_, 44U));
    return static_cast<double>(20 + std::max(1, detail_lines) * 18);
}

DialogSize DialogModel::RecommendedSize() const noexcept
{
    const int width = fields_.empty() ? kStandardDialogWidth : kFormDialogWidth;
    int body_h = static_cast<int>(HeaderHeight());

    if (!detail_.empty()) {
        body_h += 14 + static_cast<int>(DetailHeight());
    }

    if (!fields_.empty()) {
        body_h += 14;
        for (std::size_t i = 0; i < fields_.size(); ++i) {
            if (i > 0U) {
                body_h += 10;
            }
            body_h += static_cast<int>(fields_[i].row_height);
        }
    }

    // Body padding (20 top + 20 bottom) + divider (1) + footer (58) + breathing margin (8).
    const int total_h = std::clamp(body_h + 107, kMinDialogHeight, kMaxDialogHeight);
    return {width, total_h};
}

bool DialogModel::EditField(std::int64_t field_key, std::string_view text)
{
    for (auto &field : fields_) {
        if (field.key == field_key && !field.is_checkbox) {
            field.value = std::string(text);
            if (field.has_error && (!field.required || !IsBlankText(field.value))) {
                field.has_error = false;
            }
            return true;
        }
    }
    return false;
}

bool DialogModel::ToggleCheckbox(std::int64_t field_key)
{
    for (auto &field : fields_) {
        if (field.key == field_key && field.is_checkbox) {
            field.checked = !field.checked;
            return true;
        }
    }
    return false;
}

bool DialogModel::ValidateRequiredFields()
{
    bool ok = true;
    for (auto &field : fields_) {
        if (!field.is_checkbox && field.required && IsBlankText(field.value)) {
            field.has_error = true;
            ok = false;
        } else {
            field.has_error = false;
        }
    }
    return ok;
}

const DialogActionItem *DialogModel::FindAction(std::int64_t action_key) const noexcept
{
    for (const auto &item : left_actions_) {
        if (item.key == action_key) {
            return &item;
        }
    }
    for (const auto &item : right_actions_) {
        if (item.key == action_key) {
            return &item;
        }
    }
    return nullptr;
}

std::optional<std::string> DialogModel::DefaultActionId() const
{
    for (const auto &item : right_actions_) {
        if (item.is_default) {
            return item.id;
        }
    }
    for (const auto &item : left_actions_) {
        if (item.is_default) {
            return item.id;
        }
    }
    return std::nullopt;
}

std::optional<std::string> DialogModel::CancelActionId() const
{
    for (const auto &item : right_actions_) {
        if (item.is_cancel) {
            return item.id;
        }
    }
    for (const auto &item : left_actions_) {
        if (item.is_cancel) {
            return item.id;
        }
    }
    return std::nullopt;
}

DialogCompletion DialogModel::BuildCompletion(std::uint64_t dispatch_id, bool dismissed,
                                              std::string action_id) const
{
    DialogCompletion out;
    out.dispatch_id = dispatch_id;
    out.dismissed = dismissed;
    if (!dismissed) {
        out.action_id = std::move(action_id);
    }
    for (const auto &field : fields_) {
        if (field.is_checkbox) {
            out.checkbox_values.emplace(field.id, field.checked);
        } else {
            out.field_values.emplace(field.id, field.value);
        }
    }
    return out;
}

} // namespace prism::portal
