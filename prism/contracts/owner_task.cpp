#include "prism/contracts/owner_task.hpp"

#include <string_view>

namespace prism::contracts {
namespace {
bool AllowedCodePoint(std::uint32_t point, bool multiline) noexcept
{
    if (multiline && (point == '\n' || point == '\t')) {
        return true;
    }
    return point >= 0x20 && !(point >= 0x7f && point <= 0x9f) && point != 0x2028 && point != 0x2029;
}

bool ValidText(std::string_view text, std::size_t maximum, bool multiline) noexcept
{
    if (text.size() > maximum) {
        return false;
    }

    for (std::size_t at = 0; at < text.size();) {
        auto byte = static_cast<unsigned char>(text[at++]);
        std::uint32_t point = byte;
        std::uint32_t minimum{};
        unsigned remaining{};
        if (byte < 0x80) {
            if (!AllowedCodePoint(point, multiline)) {
                return false;
            }
            continue;
        }
        if ((byte & 0xe0) == 0xc0) {
            remaining = 1;
            point = byte & 0x1f;
            minimum = 0x80;
        } else if ((byte & 0xf0) == 0xe0) {
            remaining = 2;
            point = byte & 0x0f;
            minimum = 0x800;
        } else if ((byte & 0xf8) == 0xf0) {
            remaining = 3;
            point = byte & 0x07;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (remaining > text.size() - at) {
            return false;
        }
        while (remaining--) {
            byte = static_cast<unsigned char>(text[at++]);
            if ((byte & 0xc0) != 0x80) {
                return false;
            }
            point = (point << 6) | (byte & 0x3f);
        }
        if (point < minimum || point > 0x10ffff || (point >= 0xd800 && point <= 0xdfff) ||
            !AllowedCodePoint(point, multiline)) {
            return false;
        }
    }
    return true;
}

bool ValidCancelReason(OwnerTaskCancelReason reason) noexcept
{
    switch (reason) {
    case OwnerTaskCancelReason::User:
    case OwnerTaskCancelReason::Escape:
    case OwnerTaskCancelReason::UiReplaced:
    case OwnerTaskCancelReason::ScopeUnavailable:
    case OwnerTaskCancelReason::FrontendFailed:
        return true;
    case OwnerTaskCancelReason::None:
        return false;
    }
    return false;
}

bool ValidFailureCode(OwnerTaskFailureCode code) noexcept
{
    switch (code) {
    case OwnerTaskFailureCode::PreparationFailed:
    case OwnerTaskFailureCode::OperationFailed:
    case OwnerTaskFailureCode::ProviderUnavailable:
        return true;
    case OwnerTaskFailureCode::None:
        return false;
    }
    return false;
}

bool ValidChoices(const OwnerTaskRequest &request) noexcept
{
    if (request.choices.empty() || request.choices.size() > kMaxOwnerTaskChoices) {
        return false;
    }

    std::size_t text_bytes = request.title.size() + request.message.size();
    unsigned primary{};
    unsigned destructive{};
    for (std::size_t at = 0; at < request.choices.size(); ++at) {
        const auto &choice = request.choices[at];
        if (!choice.id || choice.label.empty() ||
            !ValidText(choice.label, kMaxOwnerTaskChoiceLabelBytes, false) ||
            choice.label.size() > kMaxOwnerTaskTextBytes - text_bytes) {
            return false;
        }
        for (std::size_t prior = 0; prior < at; ++prior) {
            if (request.choices[prior].id == choice.id) {
                return false;
            }
        }
        text_bytes += choice.label.size();
        switch (choice.role) {
        case OwnerTaskChoiceRole::Secondary:
            break;
        case OwnerTaskChoiceRole::Primary:
            ++primary;
            break;
        case OwnerTaskChoiceRole::Destructive:
            ++destructive;
            break;
        default:
            return false;
        }
    }

    return primary <= 1 && destructive <= 1 && primary + destructive > 0;
}
} // namespace

std::uint32_t OwnerTaskCapability(OwnerTaskKind kind) noexcept
{
    switch (kind) {
    case OwnerTaskKind::Confirmation:
        return kOwnerTaskConfirmationCapability;
    }
    return 0;
}

bool ValidateOwnerTaskRequest(const OwnerTaskRequest &request) noexcept
{
    if (!request.request_id || !OwnerTaskCapability(request.kind) || request.title.empty() ||
        !ValidText(request.title, kMaxOwnerTaskTitleBytes, false) ||
        !ValidText(request.message, kMaxOwnerTaskMessageBytes, true)) {
        return false;
    }
    return ValidChoices(request);
}

bool ValidateOwnerTaskResult(const OwnerTaskResult &result,
                             const OwnerTaskRequest &request) noexcept
{
    if (!ValidateOwnerTaskRequest(request) || result.request_id != request.request_id) {
        return false;
    }

    switch (result.outcome) {
    case OwnerTaskOutcome::Success:
        if (result.cancel_reason != OwnerTaskCancelReason::None ||
            result.failure_code != OwnerTaskFailureCode::None || !result.diagnostic.empty()) {
            return false;
        }
        for (const auto &choice : request.choices) {
            if (choice.id == result.choice_id) {
                return true;
            }
        }
        return false;
    case OwnerTaskOutcome::Cancelled:
        return !result.choice_id && ValidCancelReason(result.cancel_reason) &&
               result.failure_code == OwnerTaskFailureCode::None && result.diagnostic.empty();
    case OwnerTaskOutcome::Failed:
        return !result.choice_id && result.cancel_reason == OwnerTaskCancelReason::None &&
               ValidFailureCode(result.failure_code) &&
               ValidText(result.diagnostic, kMaxOwnerTaskDiagnosticBytes, true);
    }
    return false;
}
} // namespace prism::contracts
