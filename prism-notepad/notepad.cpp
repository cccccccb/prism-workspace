#include "notepad.hpp"

#include "prism/runtime/text_buffer.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <utility>

namespace prism::notepad {

Notepad::Notepad(const PrismHostApiV1 *host) : host_(host), writer_(host), bus_(host)
{
    if (bus_.Available()) {
        notify_sub_ = bus_.Subscribe(proto::notify::WatchEvents{},
                                     std::bind_front(&Notepad::OnNotifyEvent, this));
    }
    New();
    message_ = "Ready";
    Publish();
}

bool Notepad::HasPendingOperation() const noexcept
{
    return busy_ || static_cast<bool>(chooser_call_) || static_cast<bool>(dialog_call_) ||
           close_id_ != 0U || closing_ != NoDocument;
}

void Notepad::OnServiceReply(const PrismServiceReplyV1 &reply)
{
    bus_.OnServiceReply(reply);
}

void Notepad::OnServiceEvent(const PrismServiceEventV1 &event)
{
    bus_.OnServiceEvent(event);
}

void Notepad::HandleTypedEditDoc(std::span<const PrismValueV1> args)
{
    EditDocPayload payload{};
    if (!Contract::Decoder::DecodeEditDoc(args, payload)) {
        return;
    }

    const auto index = static_cast<std::size_t>(payload.id);
    if (index >= documents_.size() || !documents_[index].used ||
        !runtime::TextBuffer::Valid(payload.text)) {
        return;
    }

    const bool saving_editor = busy_ && saving_ && index == pending_document_;
    if (static_cast<bool>(chooser_call_) || static_cast<bool>(dialog_call_) ||
        (!saving_editor && (busy_ || close_id_ || closing_ != NoDocument))) {
        return;
    }

    documents_[index].text = std::string(payload.text);
    Publish();
}

void Notepad::HandleTypedNewDoc(std::span<const PrismValueV1>)
{
    New();
    Publish();
}

void Notepad::HandleTypedOpenPanel(std::span<const PrismValueV1>)
{
    RequestFile(false);
    Publish();
}

void Notepad::HandleTypedSave(std::span<const PrismValueV1>)
{
    const auto &doc = documents_[active_];
    if (doc.grant_id.empty() || !doc.writable) {
        RequestFile(true);
    } else {
        StartGrantedSave(active_, doc.grant_id, doc.title);
    }
    Publish();
}

void Notepad::HandleTypedSaveAs(std::span<const PrismValueV1>)
{
    RequestFile(true);
    Publish();
}

void Notepad::HandleTypedToggleDocs(std::span<const PrismValueV1>)
{
    list_ = !list_;
    Publish();
}

void Notepad::HandleTypedCancelDocs(std::span<const PrismValueV1>)
{
    list_ = false;
    Publish();
}

void Notepad::HandleTypedPagePrev(std::span<const PrismValueV1>)
{
    const auto count = std::count_if(documents_.begin(), documents_.end(),
                                     [](const Document &doc) { return doc.used; });
    const auto pages = static_cast<std::size_t>(std::max<std::ptrdiff_t>(1, (count + 1) / 2));
    tab_page_ = (tab_page_ + pages - 1) % pages;
    Publish();
}

void Notepad::HandleTypedPageNext(std::span<const PrismValueV1>)
{
    const auto count = std::count_if(documents_.begin(), documents_.end(),
                                     [](const Document &doc) { return doc.used; });
    const auto pages = static_cast<std::size_t>(std::max<std::ptrdiff_t>(1, (count + 1) / 2));
    tab_page_ = (tab_page_ + 1) % pages;
    Publish();
}

void Notepad::HandleTypedSelectDoc(std::span<const PrismValueV1> args)
{
    SelectDocPayload payload{};
    if (Contract::Decoder::DecodeSelectDoc(args, payload)) {
        Select(static_cast<std::size_t>(payload.id));
    }
    Publish();
}

void Notepad::HandleTypedCloseDoc(std::span<const PrismValueV1> args)
{
    CloseDocPayload payload{};
    if (Contract::Decoder::DecodeCloseDoc(args, payload)) {
        CloseDocument(static_cast<std::size_t>(payload.id));
    }
    Publish();
}

void Notepad::OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)
{
    using ActionHandler = void (Notepad::*)(std::span<const PrismValueV1>);
    static constexpr std::array<std::pair<LocalAction, ActionHandler>, 10> kHandlers = {{
        {LocalAction::NewDoc, &Notepad::HandleTypedNewDoc},
        {LocalAction::OpenPanel, &Notepad::HandleTypedOpenPanel},
        {LocalAction::Save, &Notepad::HandleTypedSave},
        {LocalAction::SaveAs, &Notepad::HandleTypedSaveAs},
        {LocalAction::ToggleDocs, &Notepad::HandleTypedToggleDocs},
        {LocalAction::CancelDocs, &Notepad::HandleTypedCancelDocs},
        {LocalAction::PagePrev, &Notepad::HandleTypedPagePrev},
        {LocalAction::PageNext, &Notepad::HandleTypedPageNext},
        {LocalAction::SelectDoc, &Notepad::HandleTypedSelectDoc},
        {LocalAction::CloseDoc, &Notepad::HandleTypedCloseDoc},
    }};

    const auto action = static_cast<LocalAction>(action_id);
    if (action == LocalAction::EditDoc) {
        HandleTypedEditDoc(args);
        return;
    }

    if (HasPendingOperation()) {
        return;
    }

    for (const auto &[key, handler] : kHandlers) {
        if (key == action) {
            (this->*handler)(args);
            return;
        }
    }
}

void Notepad::Select(std::size_t index)
{
    if (index >= documents_.size() || !documents_[index].used) {
        return;
    }

    active_ = index;
    std::size_t rank = 0;
    for (std::size_t i = 0; i < index; ++i) {
        rank += documents_[i].used;
    }
    tab_page_ = rank / 2;
    list_ = false;
}

void Notepad::New()
{
    for (std::size_t i = 0; i < documents_.size(); ++i) {
        if (!documents_[i].used) {
            if (document_id_ == std::numeric_limits<std::uint64_t>::max()) {
                message_ = "Document identity exhausted";
                return;
            }
            documents_[i] = {};
            documents_[i].generation = ++document_id_;
            documents_[i].used = true;
            documents_[i].title = "Untitled " + std::to_string(++untitled_);
            Select(i);
            message_ = "New document";
            return;
        }
    }
    message_ = "Eight documents are open; close one before creating another";
}

void Notepad::CloseDocument(std::size_t index)
{
    if (index >= documents_.size() || !documents_[index].used) {
        return;
    }

    closing_ = index;
    if (documents_[index].Dirty()) {
        RequestConfirmation(index);
    } else {
        Remove(index);
    }
}

void Notepad::Remove(std::size_t index)
{
    documents_[index] = {};
    // Reset the stable editor's undo history before reusing the slot.
    String("text_" + std::to_string(index), " ");
    String("text_" + std::to_string(index), "");
    closing_ = NoDocument;

    if (documents_[active_].used) {
        Select(active_);
        return;
    }
    for (std::size_t step = 1; step < documents_.size(); ++step) {
        const auto candidate = (index + documents_.size() - step) % documents_.size();
        if (documents_[candidate].used) {
            Select(candidate);
            return;
        }
    }
    New();
}

void Notepad::Action(std::string_view action)
{
    if (HasPendingOperation()) {
        return;
    }

    if (action == "new") {
        New();
    } else if (action == "open-panel" || action == "open") {
        RequestFile(false);
    } else if (action == "save-as") {
        RequestFile(true);
    } else if (action == "save") {
        const auto &doc = documents_[active_];
        if (doc.grant_id.empty() || !doc.writable) {
            RequestFile(true);
        } else {
            StartGrantedSave(active_, doc.grant_id, doc.title);
        }
    } else if (action == "close") {
        CloseDocument(active_);
    } else if (action.size() == 7 && action.starts_with("close:") && action.back() >= '0' &&
               action.back() <= '7') {
        CloseDocument(static_cast<std::size_t>(action.back() - '0'));
    } else if (action == "documents") {
        list_ = !list_;
    } else if (action == "cancel") {
        list_ = false;
    } else if (action == "page-previous" || action == "page-next") {
        const auto count = std::count_if(documents_.begin(), documents_.end(),
                                         [](const Document &doc) { return doc.used; });
        const auto pages = static_cast<std::size_t>((count + 1) / 2);
        tab_page_ = (tab_page_ + (action == "page-next" ? 1 : pages - 1)) % pages;
    } else if (action == "previous" || action == "next") {
        for (std::size_t step = 1; step <= documents_.size(); ++step) {
            const auto index = (active_ + (action == "next" ? step : documents_.size() - step)) %
                               documents_.size();
            if (documents_[index].used) {
                Select(index);
                break;
            }
        }
    } else if (action.size() == 8 && action.starts_with("select:") && action.back() >= '0' &&
               action.back() <= '7') {
        Select(static_cast<std::size_t>(action.back() - '0'));
    }
    Publish();
}

void Notepad::Edit(std::string_view action, std::string_view text)
{
    if (action.size() != 6 || !action.starts_with("edit:") || action.back() < '0' ||
        action.back() > '7' || !runtime::TextBuffer::Valid(text)) {
        return;
    }

    const auto index = static_cast<std::size_t>(action.back() - '0');
    const bool saving_editor = busy_ && saving_ && index == pending_document_;
    if (static_cast<bool>(chooser_call_) || static_cast<bool>(dialog_call_) ||
        (!saving_editor && (busy_ || close_id_ || closing_ != NoDocument)) ||
        !documents_[index].used) {
        return;
    }

    documents_[index].text = text;
    Publish();
}
} // namespace prism::notepad
