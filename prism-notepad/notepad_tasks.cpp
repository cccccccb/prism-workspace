#include "notepad.hpp"

#include <cstddef>
#include <functional>

namespace prism::notepad {

bool Notepad::SupportsCloseContinuation() const
{
    return host_ &&
           host_->struct_size >=
               offsetof(PrismHostApiV1, complete_close) + sizeof(host_->complete_close) &&
           host_->complete_close;
}

bool Notepad::RequestFile(bool save, std::string_view suggested_name)
{
    if (!bus_.Available()) {
        message_ = "File chooser service is unavailable; document retained";
        AbortClosing();
        return false;
    }

    const auto &document = documents_[active_];
    proto::file_chooser::Open req;
    req.mode = static_cast<std::uint8_t>(save ? proto::file_chooser::Mode::SaveFile
                                              : proto::file_chooser::Mode::OpenFile);
    req.title = save ? "Save File" : "Open File";
    req.parent_window = bus_.ExportParentWindow();
    req.initial_dir_token = "last";
    req.request_write = true;
    if (save) {
        if (!suggested_name.empty()) {
            req.suggested_name = std::string(suggested_name);
        } else if (!document.grant_id.empty()) {
            req.suggested_name = document.title;
        } else {
            req.suggested_name = "Untitled.txt";
        }
        req.filters = {
            {"Text & Markdown (*.txt, *.md)", {"*.txt", "*.md"}, {"text/plain", "text/markdown"}},
        };
    } else {
        req.filters = {
            {"Text & Markdown (*.txt, *.md)",
             {"*.txt", "*.md", "*.markdown", "*.json", "*.prism"},
             {"text/plain", "text/markdown"}},
        };
    }

    chooser_call_ = bus_.Send(req, std::bind_front(&Notepad::OnFileChooserReply, this));
    if (!chooser_call_) {
        message_ = "File selection could not start; document retained";
        AbortClosing();
        return false;
    }

    chooser_purpose_ = save ? ChooserPurpose::SaveAs : ChooserPurpose::Open;
    pending_document_ = active_;
    list_ = false;
    message_ = save ? "Choose where to save this document" : "Choose a UTF-8 text file";
    return true;
}

bool Notepad::RequestConfirmation(std::size_t index)
{
    if (index >= documents_.size() || !documents_[index].used) {
        AbortClosing();
        return false;
    }

    Select(index);
    closing_ = index;
    if (!bus_.Available()) {
        message_ = "Dialog service is unavailable; document retained";
        AbortClosing();
        return false;
    }

    proto::dialog::Show req;
    req.parent_window = bus_.ExportParentWindow();
    req.tone = static_cast<std::uint8_t>(proto::dialog::Tone::Warning);
    req.title = "Save changes before closing?";
    req.message = "\"" + documents_[index].title +
                  "\" has unsaved changes. If you discard, your edits will be permanently lost.";
    req.dismiss_on_escape = true;
    req.actions = {
        {.id = "discard",
         .label = "Discard",
         .role = static_cast<std::uint8_t>(proto::dialog::ActionRole::Destructive),
         .is_default = false,
         .is_cancel = false},
        {.id = "cancel",
         .label = "Cancel",
         .role = static_cast<std::uint8_t>(proto::dialog::ActionRole::Secondary),
         .is_default = false,
         .is_cancel = true},
        {.id = "save",
         .label = "Save",
         .role = static_cast<std::uint8_t>(proto::dialog::ActionRole::Primary),
         .is_default = true,
         .is_cancel = false},
    };

    dialog_call_ = bus_.Send(req, std::bind_front(&Notepad::OnDialogReply, this));
    if (!dialog_call_) {
        message_ = "Confirmation dialog could not start; document retained";
        AbortClosing();
        return false;
    }

    list_ = false;
    message_ = "Confirm unsaved changes…";
    return true;
}

void Notepad::OnDialogReply(prism::app::ServiceResult<proto::dialog::ShowReply> result)
{
    dialog_call_.Release();
    const std::size_t index = closing_;
    if (index >= documents_.size() || !documents_[index].used) {
        AbortClosing();
        Publish();
        return;
    }

    if (!result.Ok()) {
        message_ = result.diagnostic.empty() ? "Confirmation failed; document retained"
                                             : result.diagnostic;
        AbortClosing();
        Publish();
        return;
    }

    if (result.value.dismissed || result.value.action_id == "cancel") {
        message_ = "Close cancelled; document retained";
        AbortClosing();
        Publish();
        return;
    }

    if (result.value.action_id == "discard") {
        if (close_id_) {
            discard_approved_[index] = true;
            discard_snapshots_[index] = documents_[index].text;
            closing_ = NoDocument;
            ContinueOwnerClose();
        } else {
            Remove(index);
            message_ = "Discarded unsaved changes";
        }
        Publish();
        return;
    }

    if (result.value.action_id == "save") {
        Select(index);
        const auto &doc = documents_[index];
        if (doc.grant_id.empty() || !doc.writable) {
            RequestFile(true);
        } else {
            StartGrantedSave(index, doc.grant_id, doc.title);
        }
        Publish();
        return;
    }

    AbortClosing();
    Publish();
}

bool Notepad::RequestLegacyClose()
{
    if (HasPendingOperation()) {
        return false;
    }
    for (const auto &document : documents_) {
        if (document.used && document.Dirty()) {
            message_ = "Save unsaved documents before closing";
            Publish();
            return false;
        }
    }
    return true;
}

int32_t Notepad::RequestClose(const PrismCloseRequestV1 &request)
{
    if (request.struct_size < sizeof(request) || !request.request_id ||
        static_cast<bool>(chooser_call_) || static_cast<bool>(dialog_call_) || close_id_ ||
        closing_ != NoDocument) {
        return PRISM_CLOSE_REJECT_V1;
    }

    bool dirty = false;
    for (const auto &document : documents_) {
        dirty |= document.used && document.Dirty();
    }
    if (!dirty && !busy_) {
        return PRISM_CLOSE_ACCEPT_V1;
    }
    if (!SupportsCloseContinuation()) {
        message_ = "Asynchronous closing is unavailable; documents retained";
        Publish();
        return PRISM_CLOSE_REJECT_V1;
    }

    close_id_ = request.request_id;
    discard_approved_.fill(false);
    for (auto &snapshot : discard_snapshots_) {
        snapshot.clear();
    }
    list_ = false;
    if (busy_) {
        message_ = "Closing will continue after the file operation";
    } else {
        ContinueOwnerClose();
    }
    Publish();
    return PRISM_CLOSE_DEFER_V1;
}

void Notepad::ContinueOwnerClose()
{
    if (!close_id_ || busy_ || static_cast<bool>(chooser_call_) ||
        static_cast<bool>(dialog_call_)) {
        return;
    }

    closing_ = NoDocument;
    for (std::size_t i = 0; i < documents_.size(); ++i) {
        const auto &document = documents_[i];
        if (document.used && document.Dirty() &&
            (!discard_approved_[i] || discard_snapshots_[i] != document.text)) {
            RequestConfirmation(i);
            return;
        }
    }
    FinishOwnerClose(true);
}

void Notepad::FinishOwnerClose(bool accept)
{
    const auto id = close_id_;
    close_id_ = 0;
    closing_ = NoDocument;
    discard_approved_.fill(false);
    for (auto &snapshot : discard_snapshots_) {
        snapshot.clear();
    }

    if (id && SupportsCloseContinuation()) {
        if (host_->complete_close(host_->context, id,
                                  accept ? PRISM_CLOSE_ACCEPT_V1 : PRISM_CLOSE_REJECT_V1) !=
            PRISM_CLOSE_COMPLETED_V1) {
            message_ = "Close continuation was rejected; documents retained";
        }
    }
}

void Notepad::Recover() noexcept
{
    const auto close = close_id_;
    close_id_ = 0;
    closing_ = NoDocument;
    discard_approved_.fill(false);
    for (auto &snapshot : discard_snapshots_) {
        snapshot.clear();
    }

    chooser_call_.Cancel();
    chooser_purpose_ = ChooserPurpose::None;
    dialog_call_.Cancel();
    fs_call_.Cancel();
    busy_ = false;

    if (close && SupportsCloseContinuation()) {
        try {
            host_->complete_close(host_->context, close, PRISM_CLOSE_REJECT_V1);
        } catch (...) {
        }
    }

    try {
        message_ = "Operation cancelled";
        Publish();
    } catch (...) {
    }
}

void Notepad::AbortClosing()
{
    closing_ = NoDocument;
    if (close_id_) {
        FinishOwnerClose(false);
    }
}

void Notepad::SendToast(proto::notify::Tone tone, std::string title, std::string message,
                        std::uint32_t timeout_ms, std::string replace_key,
                        std::vector<proto::notify::NotifyAction> actions)
{
    if (!bus_.Available()) {
        return;
    }

    const std::string parent = bus_.ExportParentWindow();
    if (parent.empty()) {
        return;
    }

    proto::notify::Send req;
    req.scope = static_cast<std::uint8_t>(proto::notify::Scope::Window);
    req.tone = static_cast<std::uint8_t>(tone);
    req.parent_window = parent;
    req.title = std::move(title);
    req.message = std::move(message);
    req.timeout_ms = timeout_ms;
    req.replace_key = std::move(replace_key);
    req.actions = std::move(actions);

    notify_call_ = bus_.Send(req, {});
}

void Notepad::OnNotifyEvent(const proto::notify::ClientEvent &event, int)
{
    if (event.kind != "action" || HasPendingOperation()) {
        return;
    }

    if (event.action_id == "retry_save") {
        HandleTypedSave({});
    } else if (event.action_id == "choose_file") {
        HandleTypedSaveAs({});
    } else if (event.action_id == "choose_open") {
        HandleTypedOpenPanel({});
    }
}

} // namespace prism::notepad
