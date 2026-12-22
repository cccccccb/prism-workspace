#pragma once

#include "notepad_contract.hpp"

#include "prism/app/message_bus.hpp"
#include "prism/contracts/app_close.h"
#include "prism/protocols/dialog.hpp"
#include "prism/protocols/file_chooser.hpp"
#include "prism/protocols/fs.hpp"
#include "prism/protocols/notify.hpp"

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
    void Publish();
    int32_t RequestClose(const PrismCloseRequestV1 &);
    bool RequestLegacyClose();
    void Recover() noexcept;

private:
    enum class ChooserPurpose { None, Open, SaveAs };
    static constexpr std::size_t NoDocument = 8;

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
    bool SupportsCloseContinuation() const;

    bool StartGrantedOpen(const proto::file_chooser::GrantedFileItem &item);
    bool StartGrantedSave(std::size_t index, std::string grant_id, std::string display_name);
    void OnFileChooserReply(prism::app::ServiceResult<proto::file_chooser::OpenReply> result);
    void OnDialogReply(prism::app::ServiceResult<proto::dialog::ShowReply> result);
    void OnNotifyEvent(const proto::notify::ClientEvent &event, int attached_fd);
    void SendToast(proto::notify::Tone tone, std::string title, std::string message,
                   std::uint32_t timeout_ms, std::string replace_key,
                   std::vector<proto::notify::NotifyAction> actions = {});
    void OnGrantedReadReply(prism::app::ServiceResult<proto::fs::ReadTextReply> result);
    void OnGrantedWriteReply(prism::app::ServiceResult<proto::fs::WriteAtomicReply> result);

    void FinishSavedDocument(std::size_t);
    void ContinueOwnerClose();
    void FinishOwnerClose(bool accept);
    void AbortClosing();
    void String(std::string_view, std::string_view);
    void Number(std::string_view, double);
    void Boolean(std::string_view, bool);

    const PrismHostApiV1 *host_;
    Contract::Writer writer_;
    prism::app::MessageBus bus_;
    prism::app::CallGuard chooser_call_;
    prism::app::CallGuard dialog_call_;
    prism::app::CallGuard fs_call_;
    prism::app::CallGuard notify_call_;
    prism::app::ScopedSubscription notify_sub_;

    std::array<Document, 8> documents_;
    std::array<bool, 8> discard_approved_{};
    std::array<std::string, 8> discard_snapshots_;
    std::size_t active_{}, pending_document_{}, closing_{NoDocument}, tab_page_{};
    unsigned untitled_{};
    std::uint64_t close_id_{}, document_id_{};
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
