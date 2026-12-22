#include "prism/runtime/text_buffer.hpp"
#include "prism/contracts/events.hpp"

#include <unicode/ubrk.h>
#include <unicode/utf16.h>
#include <unicode/utf8.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

namespace prism::runtime {

namespace {

struct UBreakDeleter {
    void operator()(UBreakIterator *it) const noexcept
    {
        if (it) {
            ubrk_close(it);
        }
    }
};

using UBreakPtr = std::unique_ptr<UBreakIterator, UBreakDeleter>;

struct LineWindow {
    std::size_t begin{0};
    std::size_t end{0};
};

LineWindow EnclosingLineWindow(std::string_view text, std::size_t offset) noexcept
{
    offset = std::min(offset, text.size());
    std::size_t begin = offset;
    while (begin > 0U && text[begin - 1U] != '\n' && text[begin - 1U] != '\r') {
        --begin;
    }
    std::size_t end = offset;
    while (end < text.size() && text[end] != '\n' && text[end] != '\r') {
        ++end;
    }
    return {begin, end};
}

struct Utf16LineMap {
    std::vector<UChar> units;
    std::vector<std::size_t> u16_to_u8;
};

Utf16LineMap MapUtf8ToUtf16(std::string_view slice, std::size_t base_offset)
{
    Utf16LineMap out;
    out.units.reserve(slice.size());
    out.u16_to_u8.reserve(slice.size() + 1U);

    const auto *bytes = reinterpret_cast<const std::uint8_t *>(slice.data());
    const auto len = static_cast<std::int32_t>(slice.size());
    std::int32_t pos = 0;
    while (pos < len) {
        const std::size_t start = base_offset + static_cast<std::size_t>(pos);
        UChar32 cp = 0;
        U8_NEXT(bytes, pos, len, cp);
        if (cp < 0) {
            cp = 0xFFFD;
        }
        if (cp <= 0xFFFF) {
            out.units.push_back(static_cast<UChar>(cp));
            out.u16_to_u8.push_back(start);
        } else {
            out.units.push_back(U16_LEAD(cp));
            out.u16_to_u8.push_back(start);
            out.units.push_back(U16_TRAIL(cp));
            out.u16_to_u8.push_back(start);
        }
    }
    out.u16_to_u8.push_back(base_offset + slice.size());
    return out;
}

std::int32_t ByteOffsetToU16(const Utf16LineMap &map, std::size_t byte_offset) noexcept
{
    const auto it = std::lower_bound(map.u16_to_u8.begin(), map.u16_to_u8.end(), byte_offset);
    return static_cast<std::int32_t>(it - map.u16_to_u8.begin());
}

bool IsAsciiWhitespace(char ch) noexcept
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

bool HasNewline(std::string_view text) noexcept
{
    return text.find_first_of("\r\n") != std::string_view::npos;
}

std::vector<LineSpan> ParseLineSpans(std::string_view text, std::size_t slice_begin,
                                     std::size_t slice_end, bool is_document_tail,
                                     std::uint64_t &version_counter)
{
    std::vector<LineSpan> out;
    std::size_t cursor = slice_begin;
    while (cursor < slice_end) {
        std::size_t line_end = cursor;
        while (line_end < slice_end && text[line_end] != '\n' && text[line_end] != '\r') {
            ++line_end;
        }
        std::size_t nl_bytes = 0U;
        if (line_end < slice_end) {
            if (text[line_end] == '\r' && line_end + 1U < slice_end &&
                text[line_end + 1U] == '\n') {
                nl_bytes = 2U;
            } else {
                nl_bytes = 1U;
            }
        }
        out.push_back({cursor, line_end - cursor, nl_bytes, ++version_counter});
        cursor = line_end + nl_bytes;
    }

    if (out.empty() || (is_document_tail && out.back().newline_bytes > 0U)) {
        out.push_back({slice_end, 0U, 0U, ++version_counter});
    }
    return out;
}

enum class EditorCommand : std::uint8_t {
    Undo,
    Redo,
    SelectAll,
    DeleteBackward,
    DeleteForward,
    InsertNewline,
    MoveLeft,
    MoveRight,
    MoveLineStart,
    MoveLineEnd,
    MoveUp,
    MoveDown,
};

enum class KeyRequirement : std::uint8_t {
    Any = 0,
    RequireCtrl,
    ForbidCtrl,
    RequireCtrlShift,
    RequireCtrlNoShift,
};

struct EditorKeyBinding {
    contracts::HidKey key;
    KeyRequirement requirement;
    bool multiline_only;
    EditorCommand command;
};

constexpr std::array<EditorKeyBinding, 13> kEditorKeyBindings = {{
    {contracts::HidKey::Z, KeyRequirement::RequireCtrlShift, false, EditorCommand::Redo},
    {contracts::HidKey::Z, KeyRequirement::RequireCtrlNoShift, false, EditorCommand::Undo},
    {contracts::HidKey::Y, KeyRequirement::RequireCtrl, false, EditorCommand::Redo},
    {contracts::HidKey::A, KeyRequirement::RequireCtrl, false, EditorCommand::SelectAll},
    {contracts::HidKey::Backspace, KeyRequirement::Any, false, EditorCommand::DeleteBackward},
    {contracts::HidKey::Delete, KeyRequirement::Any, false, EditorCommand::DeleteForward},
    {contracts::HidKey::Enter, KeyRequirement::ForbidCtrl, true, EditorCommand::InsertNewline},
    {contracts::HidKey::Left, KeyRequirement::Any, false, EditorCommand::MoveLeft},
    {contracts::HidKey::Right, KeyRequirement::Any, false, EditorCommand::MoveRight},
    {contracts::HidKey::Home, KeyRequirement::Any, false, EditorCommand::MoveLineStart},
    {contracts::HidKey::End, KeyRequirement::Any, false, EditorCommand::MoveLineEnd},
    {contracts::HidKey::Up, KeyRequirement::Any, false, EditorCommand::MoveUp},
    {contracts::HidKey::Down, KeyRequirement::Any, false, EditorCommand::MoveDown},
}};

bool MatchesRequirement(KeyRequirement req, bool control, bool shift) noexcept
{
    switch (req) {
    case KeyRequirement::Any:
        return true;
    case KeyRequirement::RequireCtrl:
        return control;
    case KeyRequirement::ForbidCtrl:
        return !control;
    case KeyRequirement::RequireCtrlShift:
        return control && shift;
    case KeyRequirement::RequireCtrlNoShift:
        return control && !shift;
    }
    return false;
}

std::optional<EditorCommand> ResolveEditorCommand(unsigned raw_key, bool control, bool shift,
                                                  bool multiline) noexcept
{
    const auto key = static_cast<contracts::HidKey>(raw_key);
    for (const auto &binding : kEditorKeyBindings) {
        if (binding.key != key) {
            continue;
        }
        if (binding.multiline_only && !multiline) {
            continue;
        }
        if (MatchesRequirement(binding.requirement, control, shift)) {
            return binding.command;
        }
    }
    return std::nullopt;
}

} // namespace

TextBuffer::TextBuffer()
{
    lines_.push_back({0U, 0U, 0U, next_line_version_});
}

TextBuffer TextBuffer::ProjectVisualState() const
{
    TextBuffer projected;
    projected.text_ = text_;
    projected.lines_ = lines_;
    projected.next_line_version_ = next_line_version_;
    projected.document_version_ = document_version_;
    projected.cursor_ = cursor_;
    projected.anchor_ = anchor_;
    projected.composition_ = composition_;
    projected.decorations_ = decorations_;
    projected.config = config;
    projected.scroll_x = scroll_x;
    projected.scroll_y = scroll_y;
    projected.reveal = reveal;
    return projected;
}

bool TextBuffer::Valid(std::string_view text)
{
    if (text.size() > MaxBytes) {
        return false;
    }
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        if (first < 0x80) {
            if (first < 32 && first != '\n' && first != '\r' && first != '\t') {
                return false;
            }
            if (first == 127) {
                return false;
            }
            continue;
        }
        unsigned remaining = first >= 0xc2 && first <= 0xdf   ? 1
                             : first >= 0xe0 && first <= 0xef ? 2
                             : first >= 0xf0 && first <= 0xf4 ? 3
                                                              : 0;
        if (!remaining || i + remaining > text.size()) {
            return false;
        }
        const unsigned minimum = remaining == 1 ? 0x80 : remaining == 2 ? 0x800 : 0x10000;
        std::uint32_t value = first & (0x7f >> remaining);
        while (remaining--) {
            const auto byte = static_cast<unsigned char>(text[i++]);
            if ((byte & 0xc0) != 0x80) {
                return false;
            }
            value = (value << 6) | (byte & 0x3f);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
            return false;
        }
    }
    return true;
}

std::size_t TextBuffer::Next(std::string_view text, std::size_t offset)
{
    if (offset + 1 < text.size() && text[offset] == '\r' && text[offset + 1] == '\n') {
        return offset + 2;
    }
    if (offset < text.size()) {
        ++offset;
    }
    while (offset < text.size() && (static_cast<unsigned char>(text[offset]) & 0xc0) == 0x80) {
        ++offset;
    }
    return offset;
}

std::size_t TextBuffer::Previous(std::string_view text, std::size_t offset)
{
    offset = std::min(offset, text.size());
    if (offset >= 2 && text[offset - 2] == '\r' && text[offset - 1] == '\n') {
        return offset - 2;
    }
    if (offset) {
        --offset;
    }
    while (offset && (static_cast<unsigned char>(text[offset]) & 0xc0) == 0x80) {
        --offset;
    }
    return offset;
}

std::size_t TextBuffer::NextGrapheme(std::string_view text, std::size_t offset)
{
    if (offset >= text.size()) {
        return text.size();
    }
    if (text[offset] == '\r' || text[offset] == '\n') {
        return Next(text, offset);
    }

    // Fast path for plain ASCII followed by plain ASCII (no combining marks).
    const unsigned char lead = static_cast<unsigned char>(text[offset]);
    if (lead < 0x80U &&
        (offset + 1U >= text.size() || static_cast<unsigned char>(text[offset + 1U]) < 0x80U)) {
        return offset + 1U;
    }

    const LineWindow win = EnclosingLineWindow(text, offset);
    const Utf16LineMap map = MapUtf8ToUtf16(text.substr(win.begin, win.end - win.begin), win.begin);
    UErrorCode err = U_ZERO_ERROR;
    UBreakPtr it(ubrk_open(UBRK_CHARACTER, "", map.units.data(),
                           static_cast<std::int32_t>(map.units.size()), &err));
    if (U_FAILURE(err) || !it) {
        return Next(text, offset);
    }

    const std::int32_t next_u16 = ubrk_following(it.get(), ByteOffsetToU16(map, offset));
    if (next_u16 == UBRK_DONE || static_cast<std::size_t>(next_u16) >= map.u16_to_u8.size()) {
        return win.end;
    }
    return map.u16_to_u8[static_cast<std::size_t>(next_u16)];
}

std::size_t TextBuffer::PreviousGrapheme(std::string_view text, std::size_t offset)
{
    offset = std::min(offset, text.size());
    if (offset == 0U) {
        return 0U;
    }
    if (text[offset - 1U] == '\n' || text[offset - 1U] == '\r') {
        return Previous(text, offset);
    }

    if (static_cast<unsigned char>(text[offset - 1U]) < 0x80U &&
        (offset < 2U || static_cast<unsigned char>(text[offset - 2U]) < 0x80U)) {
        return offset - 1U;
    }

    const LineWindow win = EnclosingLineWindow(text, offset);
    const Utf16LineMap map = MapUtf8ToUtf16(text.substr(win.begin, win.end - win.begin), win.begin);
    UErrorCode err = U_ZERO_ERROR;
    UBreakPtr it(ubrk_open(UBRK_CHARACTER, "", map.units.data(),
                           static_cast<std::int32_t>(map.units.size()), &err));
    if (U_FAILURE(err) || !it) {
        return Previous(text, offset);
    }

    const std::int32_t prev_u16 = ubrk_preceding(it.get(), ByteOffsetToU16(map, offset));
    if (prev_u16 == UBRK_DONE || prev_u16 < 0) {
        return win.begin;
    }
    return map.u16_to_u8[static_cast<std::size_t>(prev_u16)];
}

std::size_t TextBuffer::NextWord(std::string_view text, std::size_t offset)
{
    offset = std::min(offset, text.size());
    if (offset >= text.size()) {
        return text.size();
    }
    if (text[offset] == '\r' || text[offset] == '\n') {
        return Next(text, offset);
    }

    const LineWindow win = EnclosingLineWindow(text, offset);
    const Utf16LineMap map = MapUtf8ToUtf16(text.substr(win.begin, win.end - win.begin), win.begin);
    UErrorCode err = U_ZERO_ERROR;
    UBreakPtr it(ubrk_open(UBRK_WORD, "", map.units.data(),
                           static_cast<std::int32_t>(map.units.size()), &err));
    if (U_FAILURE(err) || !it) {
        return NextGrapheme(text, offset);
    }

    std::int32_t cur = ByteOffsetToU16(map, offset);
    while (true) {
        const std::int32_t next_u16 = ubrk_following(it.get(), cur);
        if (next_u16 == UBRK_DONE || static_cast<std::size_t>(next_u16) >= map.u16_to_u8.size()) {
            return win.end;
        }
        const std::size_t byte_pos = map.u16_to_u8[static_cast<std::size_t>(next_u16)];
        const std::size_t prev_pos = map.u16_to_u8[static_cast<std::size_t>(cur)];
        cur = next_u16;
        if (byte_pos > prev_pos && !IsAsciiWhitespace(text[prev_pos])) {
            return byte_pos;
        }
        if (byte_pos == win.end) {
            return win.end;
        }
    }
}

std::size_t TextBuffer::PreviousWord(std::string_view text, std::size_t offset)
{
    offset = std::min(offset, text.size());
    if (offset == 0U) {
        return 0U;
    }
    if (text[offset - 1U] == '\n' || text[offset - 1U] == '\r') {
        return Previous(text, offset);
    }

    const LineWindow win = EnclosingLineWindow(text, offset);
    const Utf16LineMap map = MapUtf8ToUtf16(text.substr(win.begin, win.end - win.begin), win.begin);
    UErrorCode err = U_ZERO_ERROR;
    UBreakPtr it(ubrk_open(UBRK_WORD, "", map.units.data(),
                           static_cast<std::int32_t>(map.units.size()), &err));
    if (U_FAILURE(err) || !it) {
        return PreviousGrapheme(text, offset);
    }

    std::int32_t cur = ByteOffsetToU16(map, offset);
    while (true) {
        const std::int32_t prev_u16 = ubrk_preceding(it.get(), cur);
        if (prev_u16 == UBRK_DONE || prev_u16 <= 0) {
            return win.begin;
        }
        const std::size_t byte_pos = map.u16_to_u8[static_cast<std::size_t>(prev_u16)];
        cur = prev_u16;
        if (!IsAsciiWhitespace(text[byte_pos])) {
            return byte_pos;
        }
    }
}

std::pair<std::size_t, std::size_t> TextBuffer::WordBoundsAt(std::string_view text,
                                                             std::size_t offset)
{
    offset = std::min(offset, text.size());
    if (text.empty()) {
        return {0U, 0U};
    }

    const LineWindow win = EnclosingLineWindow(text, offset);
    if (win.begin == win.end) {
        return {win.begin, win.end};
    }

    const Utf16LineMap map = MapUtf8ToUtf16(text.substr(win.begin, win.end - win.begin), win.begin);
    UErrorCode err = U_ZERO_ERROR;
    UBreakPtr it(ubrk_open(UBRK_WORD, "", map.units.data(),
                           static_cast<std::int32_t>(map.units.size()), &err));
    if (U_FAILURE(err) || !it) {
        return {offset, NextGrapheme(text, offset)};
    }

    const std::int32_t u16_pos = ByteOffsetToU16(
        map, offset == win.end && offset > win.begin ? PreviousGrapheme(text, offset) : offset);
    const std::int32_t end_u16 = ubrk_following(it.get(), u16_pos);
    const std::int32_t start_u16 =
        ubrk_isBoundary(it.get(), u16_pos) ? u16_pos : ubrk_preceding(it.get(), u16_pos);
    const std::size_t begin =
        start_u16 >= 0 && static_cast<std::size_t>(start_u16) < map.u16_to_u8.size()
            ? map.u16_to_u8[static_cast<std::size_t>(start_u16)]
            : win.begin;
    const std::size_t end = end_u16 >= 0 && static_cast<std::size_t>(end_u16) < map.u16_to_u8.size()
                                ? map.u16_to_u8[static_cast<std::size_t>(end_u16)]
                                : win.end;
    return {begin, std::max(begin, end)};
}

void TextBuffer::RebuildLineIndex()
{
    lines_ = ParseLineSpans(text_, 0U, text_.size(), true, next_line_version_);
}

std::size_t TextBuffer::LineAtOffset(std::size_t offset) const noexcept
{
    if (lines_.size() <= 1U) {
        return 0U;
    }
    offset = std::min(offset, text_.size());
    const auto it =
        std::upper_bound(lines_.begin(), lines_.end(), offset,
                         [](std::size_t key, const LineSpan &span) { return key < span.start; });
    if (it == lines_.begin()) {
        return 0U;
    }
    return static_cast<std::size_t>((it - lines_.begin()) - 1);
}

void TextBuffer::UpdateLinesForEdit(std::size_t start, std::size_t removed_len,
                                    std::string_view inserted)
{
    const std::ptrdiff_t delta =
        static_cast<std::ptrdiff_t>(inserted.size()) - static_cast<std::ptrdiff_t>(removed_len);
    const std::size_t first_line = LineAtOffset(start);
    const std::size_t last_line = LineAtOffset(start + removed_len);
    const bool single_line_edit =
        first_line == last_line && !HasNewline(inserted) &&
        start + removed_len <= lines_[first_line].start + lines_[first_line].length;

    if (single_line_edit) {
        lines_[first_line].length = static_cast<std::size_t>(
            static_cast<std::ptrdiff_t>(lines_[first_line].length) + delta);
        lines_[first_line].version = ++next_line_version_;
        for (std::size_t i = first_line + 1U; i < lines_.size(); ++i) {
            lines_[i].start =
                static_cast<std::size_t>(static_cast<std::ptrdiff_t>(lines_[i].start) + delta);
        }
        return;
    }

    const std::size_t region_start = lines_[first_line].start;
    const std::size_t old_region_end =
        lines_[last_line].start + lines_[last_line].length + lines_[last_line].newline_bytes;
    const std::size_t new_region_end =
        static_cast<std::size_t>(static_cast<std::ptrdiff_t>(old_region_end) + delta);
    const bool is_tail = last_line + 1U == lines_.size();

    auto replacement =
        ParseLineSpans(text_, region_start, new_region_end, is_tail, next_line_version_);

    for (std::size_t i = last_line + 1U; i < lines_.size(); ++i) {
        lines_[i].start =
            static_cast<std::size_t>(static_cast<std::ptrdiff_t>(lines_[i].start) + delta);
    }

    lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(first_line),
                 lines_.begin() + static_cast<std::ptrdiff_t>(last_line + 1U));
    lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(first_line), replacement.begin(),
                  replacement.end());
}

void TextBuffer::ApplyRangeEdit(std::size_t start, std::size_t removed_len,
                                std::string_view inserted)
{
    text_.replace(start, removed_len, inserted);
    UpdateLinesForEdit(start, removed_len, inserted);
    ++document_version_;
}

void TextBuffer::PushUndoDelta(EditDelta delta)
{
    if (undo_.size() >= MaxUndoDeltas) {
        undo_.pop_front();
    }
    undo_.push_back(std::move(delta));
    redo_.clear();
}

std::size_t TextBuffer::ClampOffset(std::size_t offset) const noexcept
{
    offset = std::min(offset, text_.size());
    while (offset > 0U && offset < text_.size() &&
           (static_cast<unsigned char>(text_[offset]) & 0xc0U) == 0x80U) {
        --offset;
    }
    if (offset > 0U && offset < text_.size() && text_[offset] == '\n' &&
        text_[offset - 1U] == '\r') {
        --offset;
    }
    return offset;
}

bool TextBuffer::Assign(std::string text)
{
    if (!Valid(text) || text == text_) {
        return false;
    }
    text_ = std::move(text);
    cursor_ = anchor_ = 0U;
    undo_.clear();
    redo_.clear();
    composition_ = {};
    RebuildLineIndex();
    ++document_version_;
    scroll_x = scroll_y = 0.0;
    reveal = true;
    return true;
}

void TextBuffer::Select(std::size_t offset, bool extend)
{
    cursor_ = ClampOffset(offset);
    if (!extend) {
        anchor_ = cursor_;
    }
    reveal = true;
}

void TextBuffer::SelectWordAt(std::size_t offset)
{
    const auto [begin, end] = WordBoundsAt(text_, offset);
    anchor_ = begin;
    cursor_ = end;
    reveal = true;
}

std::string TextBuffer::Selection() const
{
    const auto start = std::min(cursor_, anchor_);
    const auto end = std::max(cursor_, anchor_);
    return text_.substr(start, end - start);
}

bool TextBuffer::Insert(std::string_view text)
{
    if (config.read_only) {
        return false;
    }
    const auto start = std::min(cursor_, anchor_);
    const auto end = std::max(cursor_, anchor_);
    if (!Valid(text) || text_.size() - (end - start) + text.size() > MaxBytes ||
        (text.empty() && start == end)) {
        return false;
    }

    EditDelta delta;
    delta.offset = start;
    delta.removed = text_.substr(start, end - start);
    delta.inserted = std::string(text);
    delta.before_cursor = cursor_;
    delta.before_anchor = anchor_;

    ApplyRangeEdit(start, end - start, text);
    cursor_ = anchor_ = start + text.size();
    delta.after_cursor = cursor_;
    delta.after_anchor = anchor_;
    PushUndoDelta(std::move(delta));
    composition_ = {};
    reveal = true;
    return true;
}

bool TextBuffer::Undo()
{
    if (config.read_only || undo_.empty()) {
        return false;
    }
    EditDelta delta = std::move(undo_.back());
    undo_.pop_back();

    ApplyRangeEdit(delta.offset, delta.inserted.size(), delta.removed);
    cursor_ = ClampOffset(delta.before_cursor);
    anchor_ = ClampOffset(delta.before_anchor);
    redo_.push_back(std::move(delta));
    composition_ = {};
    reveal = true;
    return true;
}

bool TextBuffer::Redo()
{
    if (config.read_only || redo_.empty()) {
        return false;
    }
    EditDelta delta = std::move(redo_.back());
    redo_.pop_back();

    ApplyRangeEdit(delta.offset, delta.removed.size(), delta.inserted);
    cursor_ = ClampOffset(delta.after_cursor);
    anchor_ = ClampOffset(delta.after_anchor);
    undo_.push_back(std::move(delta));
    composition_ = {};
    reveal = true;
    return true;
}

void TextBuffer::SetComposition(std::string preedit, std::size_t preedit_cursor)
{
    if (config.read_only || !Valid(preedit)) {
        return;
    }
    composition_.start = std::min(cursor_, anchor_);
    composition_.preedit_text = std::move(preedit);
    composition_.preedit_cursor = std::min(preedit_cursor, composition_.preedit_text.size());
    reveal = true;
}

bool TextBuffer::CommitComposition(std::string_view committed)
{
    composition_ = {};
    return Insert(committed);
}

void TextBuffer::CancelComposition()
{
    composition_ = {};
    reveal = true;
}

bool TextBuffer::DeleteUnit(bool backward, bool by_word)
{
    if (config.read_only) {
        return false;
    }
    if (cursor_ == anchor_) {
        if (by_word) {
            anchor_ = backward ? PreviousWord(text_, cursor_) : NextWord(text_, cursor_);
        } else {
            anchor_ = backward ? PreviousGrapheme(text_, cursor_) : NextGrapheme(text_, cursor_);
        }
    }
    return Insert("");
}

std::size_t TextBuffer::MoveHorizontal(bool forward, bool by_word, bool extend) const
{
    if (!extend && anchor_ != cursor_) {
        return forward ? std::max(anchor_, cursor_) : std::min(anchor_, cursor_);
    }
    if (by_word) {
        return forward ? NextWord(text_, cursor_) : PreviousWord(text_, cursor_);
    }
    return forward ? NextGrapheme(text_, cursor_) : PreviousGrapheme(text_, cursor_);
}

std::size_t TextBuffer::MoveVertical(bool up) const
{
    const std::size_t line_idx = LineAtOffset(cursor_);
    const auto &cur = lines_[line_idx];
    std::size_t column = 0U;
    for (std::size_t p = cur.start; p < cursor_; p = NextGrapheme(text_, p)) {
        ++column;
    }

    if (up && line_idx == 0U) {
        return 0U;
    }
    if (!up && line_idx + 1U >= lines_.size()) {
        return text_.size();
    }

    const auto &dest = lines_[up ? line_idx - 1U : line_idx + 1U];
    std::size_t target = dest.start;
    const std::size_t dest_end = dest.start + dest.length;
    while (column-- > 0U && target < dest_end) {
        target = NextGrapheme(text_, target);
    }
    return target;
}

bool TextBuffer::Key(unsigned key, bool control, bool shift, bool multiline)
{
    const auto command = ResolveEditorCommand(key, control, shift, multiline);
    if (!command) {
        return false;
    }

    switch (*command) {
    case EditorCommand::Undo:
        return Undo();
    case EditorCommand::Redo:
        return Redo();
    case EditorCommand::SelectAll:
        anchor_ = 0U;
        cursor_ = text_.size();
        reveal = true;
        return true;
    case EditorCommand::DeleteBackward:
        return DeleteUnit(true, control);
    case EditorCommand::DeleteForward:
        return DeleteUnit(false, control);
    case EditorCommand::InsertNewline:
        return Insert(text_.find("\r\n") == std::string::npos ? "\n" : "\r\n");
    case EditorCommand::MoveLeft:
        Select(MoveHorizontal(false, control, shift), shift);
        return true;
    case EditorCommand::MoveRight:
        Select(MoveHorizontal(true, control, shift), shift);
        return true;
    case EditorCommand::MoveLineStart: {
        const auto &line = lines_[LineAtOffset(cursor_)];
        Select(control ? 0U : line.start, shift);
        return true;
    }
    case EditorCommand::MoveLineEnd: {
        const auto &line = lines_[LineAtOffset(cursor_)];
        Select(control ? text_.size() : (line.start + line.length), shift);
        return true;
    }
    case EditorCommand::MoveUp:
        Select(MoveVertical(true), shift);
        return true;
    case EditorCommand::MoveDown:
        Select(MoveVertical(false), shift);
        return true;
    }
    return false;
}

} // namespace prism::runtime
