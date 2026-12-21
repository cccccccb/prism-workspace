#include "notepad.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace prism::notepad {

void Notepad::String(std::string_view key, std::string_view text)
{
    PrismValueV1 value{};
    value.kind = PRISM_VALUE_STRING_V1;
    value.as.string = {text.data(), text.size()};
    host_->set_binding(host_->context, {key.data(), key.size()}, value);
}

void Notepad::Number(std::string_view key, double number)
{
    PrismValueV1 value{};
    value.kind = PRISM_VALUE_NUMBER_V1;
    value.as.number = number;
    host_->set_binding(host_->context, {key.data(), key.size()}, value);
}

void Notepad::Boolean(std::string_view key, bool state)
{
    PrismValueV1 value{};
    value.kind = PRISM_VALUE_BOOL_V1;
    value.as.boolean = state;
    host_->set_binding(host_->context, {key.data(), key.size()}, value);
}

void Notepad::Publish()
{
    const bool normal = !list_;
    const bool available = !HasPendingOperation();
    const auto total = std::count_if(documents_.begin(), documents_.end(),
                                     [](const Document &doc) { return doc.used; });
    const std::size_t max_page = total > 0 ? static_cast<std::size_t>((total - 1) / 2) : 0;
    tab_page_ = std::min(tab_page_, max_page);

    std::vector<std::string> owned_labels;
    owned_labels.reserve(documents_.size());
    std::vector<DocItem> doc_items;
    doc_items.reserve(documents_.size());

    std::size_t rank = 0;
    for (std::size_t i = 0; i < documents_.size(); ++i) {
        const auto &doc = documents_[i];
        if (!doc.used) {
            continue;
        }

        const bool in_page = (rank / 2 == tab_page_) && normal;
        ++rank;
        owned_labels.push_back((doc.Dirty() ? "● " : "") + doc.title);
        doc_items.push_back({static_cast<double>(i), owned_labels.back(), doc.text, doc.Dirty(),
                             i == active_ && normal, in_page});
    }

    const auto &active_doc = documents_[active_];
    const std::string title = (active_doc.Dirty() ? "● " : "") + active_doc.title;
    const std::string summary =
        std::to_string(1 + std::count(active_doc.text.begin(), active_doc.text.end(), '\n')) +
        " lines · " + (active_doc.Dirty() ? "Unsaved" : "UTF-8");

    const auto batch = writer_.Batch();
    writer_.SetTitle(title);
    writer_.SetPath(active_doc.grant_id.empty() ? std::string{} : active_doc.title);
    writer_.SetStatus(message_);
    writer_.SetSummary(summary);
    writer_.SetDocs(doc_items);
    writer_.SetShowDocList(list_);
    writer_.SetBusy(busy_);
    writer_.SetAvailable(available);
    writer_.SetEditable(available || (busy_ && saving_));
    writer_.SetHasPages(total > 2);
}

} // namespace prism::notepad
