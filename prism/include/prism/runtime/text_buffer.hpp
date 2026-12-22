#pragma once

#include "prism/contracts/display_list.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace prism::runtime {

struct TextEditorConfig {
    bool soft_wrap{false};
    std::uint8_t tab_width{4};
    bool read_only{false};
    bool show_line_numbers{false};

    bool operator==(const TextEditorConfig &) const noexcept = default;
};

enum class TextDecorationKind : std::uint8_t {
    ForegroundColor = 0,
    BackgroundHighlight,
    Underline,
    CompositionUnderline,
};

struct TextSpanDecoration {
    std::size_t start{0};
    std::size_t end{0};
    TextDecorationKind kind{TextDecorationKind::BackgroundHighlight};
    contracts::Color color{255, 255, 255, 255};

    bool operator==(const TextSpanDecoration &) const noexcept = default;
};

struct CompositionState {
    std::size_t start{0};
    std::string preedit_text;
    std::size_t preedit_cursor{0};

    bool Active() const noexcept
    {
        return !preedit_text.empty();
    }

    bool operator==(const CompositionState &) const noexcept = default;
};

struct LineSpan {
    std::size_t start{0};
    std::size_t length{0};        // UTF-8 byte length excluding line break
    std::size_t newline_bytes{0}; // 0, 1 ('\n'/'\r'), or 2 ("\r\n")
    std::uint64_t version{1};
};

// Document storage & editing model for TextField, TextArea, and adaptable editors.
// Maintains an incremental logical line table (for dirty-line shaping & virtualization),
// bounded delta undo/redo, ICU UAX #29 grapheme/word navigation, IME preedit state,
// and span decoration slots.
class TextBuffer {
public:
    static constexpr std::size_t MaxBytes = 16 * 1024 * 1024;
    static constexpr std::size_t MaxUndoDeltas = 256;

    TextBuffer();

    static bool Valid(std::string_view text);
    static std::size_t Next(std::string_view text, std::size_t offset);
    static std::size_t Previous(std::string_view text, std::size_t offset);
    static std::size_t NextGrapheme(std::string_view text, std::size_t offset);
    static std::size_t PreviousGrapheme(std::string_view text, std::size_t offset);
    static std::size_t NextWord(std::string_view text, std::size_t offset);
    static std::size_t PreviousWord(std::string_view text, std::size_t offset);
    static std::pair<std::size_t, std::size_t> WordBoundsAt(std::string_view text,
                                                            std::size_t offset);

    bool Assign(std::string text);
    bool Insert(std::string_view text);
    bool Key(unsigned key, bool control, bool shift, bool multiline);
    void Select(std::size_t offset, bool extend = false);
    void SelectWordAt(std::size_t offset);
    bool Undo();
    bool Redo();

    void SetComposition(std::string preedit, std::size_t preedit_cursor);
    bool CommitComposition(std::string_view committed);
    void CancelComposition();

    const CompositionState &Composition() const noexcept
    {
        return composition_;
    }

    void SetDecorations(std::vector<TextSpanDecoration> decorations)
    {
        decorations_ = std::move(decorations);
    }

    std::span<const TextSpanDecoration> Decorations() const noexcept
    {
        return decorations_;
    }

    const std::string &Text() const noexcept
    {
        return text_;
    }

    std::size_t Cursor() const noexcept
    {
        return cursor_;
    }

    std::size_t Anchor() const noexcept
    {
        return anchor_;
    }

    std::size_t LineCount() const noexcept
    {
        return lines_.size();
    }

    std::size_t LineAtOffset(std::size_t offset) const noexcept;

    const LineSpan &LineSpanAt(std::size_t line_index) const noexcept
    {
        return lines_[line_index];
    }

    std::string_view LineText(std::size_t line_index) const noexcept
    {
        const auto &span = lines_[line_index];
        return std::string_view(text_).substr(span.start, span.length);
    }

    std::span<const LineSpan> Lines() const noexcept
    {
        return lines_;
    }

    std::uint64_t DocumentVersion() const noexcept
    {
        return document_version_;
    }

    std::size_t UndoDepth() const noexcept
    {
        return undo_.size();
    }

    std::size_t RedoDepth() const noexcept
    {
        return redo_.size();
    }

    std::string Selection() const;
    // Candidate rendering needs the current view, never the live undo/redo history.
    TextBuffer ProjectVisualState() const;

    TextEditorConfig config{};
    double scroll_x{}, scroll_y{};
    bool reveal{true};

private:
    struct EditDelta {
        std::size_t offset{0};
        std::string removed;
        std::string inserted;
        std::size_t before_cursor{0};
        std::size_t before_anchor{0};
        std::size_t after_cursor{0};
        std::size_t after_anchor{0};
    };

    void RebuildLineIndex();
    void ApplyRangeEdit(std::size_t start, std::size_t removed_len, std::string_view inserted);
    void UpdateLinesForEdit(std::size_t start, std::size_t removed_len, std::string_view inserted);
    void PushUndoDelta(EditDelta delta);
    std::size_t ClampOffset(std::size_t offset) const noexcept;
    bool DeleteUnit(bool backward, bool by_word);
    std::size_t MoveHorizontal(bool forward, bool by_word, bool extend) const;
    std::size_t MoveVertical(bool up) const;

    std::string text_;
    std::vector<LineSpan> lines_;
    std::uint64_t next_line_version_{1};
    std::uint64_t document_version_{1};
    std::size_t cursor_{}, anchor_{};
    std::deque<EditDelta> undo_, redo_;
    CompositionState composition_{};
    std::vector<TextSpanDecoration> decorations_;
};

using TextDocument = TextBuffer;

} // namespace prism::runtime
