#pragma once

#include "notepad_contract.hpp"

#include "prism/app/message_bus.hpp"
#include "prism/contracts/app_close.h"
#include "prism/contracts/app_feedback.h"
#include "prism/contracts/app_task.h"
#include "prism/protocols/file_chooser.hpp"
#include "prism/protocols/fs.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace prism::notepad {

struct Document {
    bool used{};
    std::uint64_t generation{};
    std::string title;
    std::string grant_id;
    bool writable{};
    std::uint64_t mtime_ms{};
    std::string text;
    std::string saved;

    bool Dirty() const
    {
        return text != saved;
    }
};

class Notepad {
public:
    explicit Notepad(const PrismHostApiV1 *host);
    void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args);
    void OnServiceReply(const PrismServiceReplyV1 &reply);
    void OnServiceEvent(const PrismServiceEventV1 &event);
    void Action(std::string_view);
    void Edit(std::string_view, std::string_view);
    void TaskComplete(const PrismTaskResultV1 &);
    void Publish();
    int32_t RequestClose(const PrismCloseRequestV1 &);
    bool RequestLegacyClose();
    void Recover() noexcept;
    void FeedbackResult(const PrismFeedbackResultV1 &);
    void FeedbackAction(const PrismFeedbackActionEventV1 &);

private:
    enum class TaskPurpose { None, Confirm, Abandoned };
    enum class ChooserPurpose { None, Open, SaveAs };
    static constexpr std::size_t NoDocument = 8;
    enum class FeedbackPurpose { None, SaveFailure, OpenFailure };

    struct FeedbackState {
        std::uint64_t id{}, generation{};
        std::size_t document{NoDocument};
        FeedbackPurpose purpose{FeedbackPurpose::None};
        std::string document_grant;
        std::string operation_grant;
        std::string operation_name;
    };

    bool HasPendingOperation() const noexcept;
    void New();
    void CloseDocument(std::size_t);
    void HandleTypedNewDoc(std::span<const PrismValueV1>);
    void HandleTypedOpenPanel(std::span<const PrismValueV1>);
    void HandleTypedSave(std::span<const PrismValueV1>);
    void HandleTypedSaveAs(std::span<const PrismValueV1>);
    void HandleTypedToggleDocs(std::span<const PrismValueV1>);
    void HandleTypedCancelDocs(std::span<const PrismValueV1>);
    void HandleTypedPagePrev(std::span<const PrismValueV1>);
    void HandleTypedPageNext(std::span<const PrismValueV1>);
    void HandleTypedSelectDoc(std::span<const PrismValueV1>);
    void HandleTypedCloseDoc(std::span<const PrismValueV1>);
    void HandleTypedEditDoc(std::span<const PrismValueV1>);
    void Remove(std::size_t);
    void Select(std::size_t);

    bool RequestFile(bool save, std::string_view suggested_name = {});
    bool RequestConfirmation(std::size_t);
    bool SupportsTasks(std::uint32_t capability) const;
    bool SupportsCloseContinuation() const;

    bool StartGrantedOpen(const proto::file_chooser::GrantedFileItem &item);
    bool StartGrantedSave(std::size_t index, std::string grant_id, std::string display_name);
    void OnFileChooserReply(prism::app::ServiceResult<proto::file_chooser::OpenReply> result);
    void OnGrantedReadReply(prism::app::ServiceResult<proto::fs::ReadTextReply> result);
    void OnGrantedWriteReply(prism::app::ServiceResult<proto::fs::WriteAtomicReply> result);

    void FinishSavedDocument(std::size_t);
    void ContinueOwnerClose();
    void FinishOwnerClose(bool accept);
    void AbortClosing();
    void String(std::string_view, std::string_view);
    void Number(std::string_view, double);
    void Boolean(std::string_view, bool);
    bool SupportsFeedback() const noexcept;
    void ClearFeedback() noexcept;
    void ShowFeedback(std::uint32_t kind, std::string_view title, std::string_view message,
                      FeedbackPurpose purpose = FeedbackPurpose::None,
                      std::string_view operation_grant = {},
                      std::string_view operation_name = {}) noexcept;
    void ShowFileFailure(bool save, std::string_view reason, std::string_view grant_id,
                         std::string_view name) noexcept;
    void ShowSavedFeedback() noexcept;

    const PrismHostApiV1 *host_;
    Contract::Writer writer_;
    prism::app::MessageBus bus_;
    prism::app::CallGuard chooser_call_;
    prism::app::CallGuard fs_call_;

    std::array<Document, 8> documents_;
    std::array<bool, 8> discard_approved_{};
    std::array<std::string, 8> discard_snapshots_;
    std::size_t active_{}, pending_document_{}, closing_{NoDocument}, tab_page_{};
    unsigned untitled_{};
    std::uint64_t request_id_{}, close_id_{}, document_id_{};
    FeedbackState feedback_;
    FeedbackState pending_feedback_;
    TaskPurpose task_purpose_{TaskPurpose::None};
    ChooserPurpose chooser_purpose_{ChooserPurpose::None};
    bool busy_{}, saving_{}, list_{};
    std::string message_;
    std::string submitted_text_;
    std::string submitted_grant_;
    std::string submitted_name_;
    bool submitted_writable_{false};
    std::uint64_t submitted_mtime_ms_{0};
};

} // namespace prism::notepad
