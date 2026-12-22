#include "notepad.hpp"

#include "prism/runtime/text_buffer.hpp"

#include <functional>
#include <limits>
#include <utility>

namespace prism::notepad {

void Notepad::OnFileChooserReply(prism::app::ServiceResult<proto::file_chooser::OpenReply> result)
{
    const auto purpose = chooser_purpose_;
    chooser_purpose_ = ChooserPurpose::None;
    chooser_call_.Release();

    if (purpose == ChooserPurpose::None) {
        return;
    }

    if (!result.Ok()) {
        message_ = result.diagnostic.empty() ? "File chooser failed; document retained"
                                             : result.diagnostic;
        AbortClosing();
        Publish();
        return;
    }

    if (!result.value.accepted || result.value.items.empty()) {
        message_ = "Cancelled; document retained";
        AbortClosing();
        Publish();
        return;
    }

    const auto &item = result.value.items.front();
    if (item.grant_id.empty() || item.is_directory) {
        message_ = "Invalid file selection; document retained";
        AbortClosing();
        Publish();
        return;
    }

    if (purpose == ChooserPurpose::SaveAs) {
        StartGrantedSave(pending_document_, item.grant_id, item.display_name);
    } else {
        StartGrantedOpen(item);
    }
    Publish();
}

bool Notepad::StartGrantedOpen(const proto::file_chooser::GrantedFileItem &item)
{
    if (busy_ || item.grant_id.empty()) {
        return false;
    }

    for (std::size_t i = 0; i < documents_.size(); ++i) {
        if (documents_[i].used && documents_[i].grant_id == item.grant_id) {
            Select(i);
            message_ = "Switched to the already open document";
            return true;
        }
    }

    std::size_t target = NoDocument;
    for (std::size_t i = 0; i < documents_.size(); ++i) {
        if (!documents_[i].used) {
            target = i;
            break;
        }
    }
    if (target == NoDocument) {
        message_ = "Close a document before opening another (maximum eight)";
        return false;
    }

    fs_call_ = bus_.Send(proto::fs::ReadGrantedText{.grant_id = item.grant_id},
                         std::bind_front(&Notepad::OnGrantedReadReply, this));
    if (!fs_call_) {
        message_ = "File read request could not start; document retained";
        return false;
    }

    busy_ = true;
    saving_ = false;
    pending_document_ = target;
    submitted_grant_ = item.grant_id;
    submitted_name_ = item.display_name.empty() ? std::string("Untitled") : item.display_name;
    submitted_writable_ = item.writable;
    submitted_mtime_ms_ = item.mtime_ms;
    message_ = "Opening…";
    return true;
}

bool Notepad::StartGrantedSave(std::size_t index, std::string grant_id, std::string display_name)
{
    if (busy_ || index >= documents_.size() || !documents_[index].used || grant_id.empty()) {
        return false;
    }

    for (std::size_t i = 0; i < documents_.size(); ++i) {
        if (i != index && documents_[i].used && documents_[i].grant_id == grant_id) {
            message_ = "That file is open in another document";
            AbortClosing();
            return false;
        }
    }

    const std::string snapshot = documents_[index].text;
    fs_call_ = bus_.Send(proto::fs::WriteGrantedAtomic{.grant_id = grant_id, .content = snapshot},
                         std::bind_front(&Notepad::OnGrantedWriteReply, this));
    if (!fs_call_) {
        message_ = "File write request could not start; document retained";
        AbortClosing();
        return false;
    }

    busy_ = true;
    saving_ = true;
    pending_document_ = index;
    submitted_text_ = snapshot;
    submitted_grant_ = std::move(grant_id);
    submitted_name_ = display_name.empty() ? documents_[index].title : std::move(display_name);
    submitted_writable_ = true;
    message_ = "Saving… You can continue editing";
    return true;
}

void Notepad::OnGrantedReadReply(prism::app::ServiceResult<proto::fs::ReadTextReply> result)
{
    fs_call_.Release();
    if (!busy_ || saving_) {
        return;
    }

    busy_ = false;
    if (!result.Ok()) {
        message_ = result.diagnostic.empty() ? "Could not read file; document retained"
                                             : result.diagnostic;
        SendToast(proto::notify::Tone::Error, "Could not open " + submitted_name_, message_, 6000,
                  "notepad.open", {{"choose_open", "Choose File", true}});
        Publish();
        return;
    }

    if (!runtime::TextBuffer::Valid(result.value.content)) {
        message_ = "File is not valid UTF-8 text; document retained";
        SendToast(proto::notify::Tone::Error, "Unsupported encoding", message_, 6000,
                  "notepad.open", {{"choose_open", "Choose File", true}});
        Publish();
        return;
    }

    if (document_id_ == std::numeric_limits<std::uint64_t>::max()) {
        message_ = "Document identity exhausted; existing documents retained";
        Publish();
        return;
    }

    auto &document = documents_[pending_document_];
    document.used = true;
    document.generation = ++document_id_;
    document.title = submitted_name_;
    document.grant_id = submitted_grant_;
    document.writable = submitted_writable_;
    document.mtime_ms = submitted_mtime_ms_;
    document.saved = result.value.content;
    document.text = std::move(result.value.content);
    Select(pending_document_);
    message_ = "Opened UTF-8 text";
    Publish();
}

void Notepad::OnGrantedWriteReply(prism::app::ServiceResult<proto::fs::WriteAtomicReply> result)
{
    fs_call_.Release();
    if (!busy_ || !saving_) {
        return;
    }

    busy_ = false;
    if (!result.Ok()) {
        message_ = result.diagnostic.empty() ? "Could not save file; document retained"
                                             : result.diagnostic;
        AbortClosing();
        SendToast(proto::notify::Tone::Error, "Could not save " + submitted_name_, message_, 6000,
                  "notepad.save",
                  {{"choose_file", "Choose File", false}, {"retry_save", "Retry", true}});
        Publish();
        return;
    }

    auto &document = documents_[pending_document_];
    document.used = true;
    document.grant_id = submitted_grant_;
    document.writable = true;
    document.title = submitted_name_;
    document.saved = submitted_text_;
    message_ = document.text != document.saved ? "Saved snapshot; newer edits are still unsaved"
                                               : "Saved successfully";

    if (document.text == document.saved && !close_id_ && closing_ != pending_document_) {
        SendToast(proto::notify::Tone::Success, "Saved " + document.title,
                  "Changes written to disk.", 2500, "notepad.save");
    }

    FinishSavedDocument(pending_document_);
    Publish();
}

void Notepad::FinishSavedDocument(std::size_t index)
{
    if (close_id_) {
        closing_ = NoDocument;
        ContinueOwnerClose();
    } else if (saving_ && closing_ == index) {
        if (documents_[index].Dirty()) {
            RequestConfirmation(index);
        } else {
            Remove(index);
            message_ = "Document saved and closed";
        }
    }
}

} // namespace prism::notepad
