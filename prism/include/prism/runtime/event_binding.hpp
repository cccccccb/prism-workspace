#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace prism::runtime {

enum class EventSlot : std::uint8_t {
    Click = 0,
    Edit,
    Change,
    Commit,
    HoverEnter,
    HoverLeave,
    Count,
};

enum class EventTargetKind : std::uint8_t {
    None = 0,
    NamedAction,
    LumenActionCall,
    LumenLocalMut,
};

struct EventRowRef {
    std::uint32_t list_index{0};
    std::int64_t row_key{0};

    bool operator==(const EventRowRef &) const = default;
};

struct EventBinding {
    EventTargetKind kind{EventTargetKind::None};
    std::string action_name;
    std::uint32_t target_id{0};
    bool has_row{false};
    std::uint32_t list_index{0};
    std::uint32_t list_slot{0};
    std::int64_t row_key{0};
    std::vector<EventRowRef> parent_rows;

    static EventBinding Named(std::string name)
    {
        EventBinding out;
        if (!name.empty()) {
            out.kind = EventTargetKind::NamedAction;
            out.action_name = std::move(name);
        }
        return out;
    }

    static EventBinding LumenAction(std::string name, std::uint32_t call_id, bool has_row = false,
                                    std::uint32_t list_index = 0, std::uint32_t list_slot = 0,
                                    std::int64_t row_key = 0,
                                    std::vector<EventRowRef> parent_rows = {})
    {
        EventBinding out;
        out.kind = EventTargetKind::LumenActionCall;
        out.action_name = std::move(name);
        out.target_id = call_id;
        out.has_row = has_row;
        out.list_index = list_index;
        out.list_slot = list_slot;
        out.row_key = row_key;
        out.parent_rows = std::move(parent_rows);
        return out;
    }

    static EventBinding LumenMutation(std::uint32_t mutation_id)
    {
        EventBinding out;
        out.kind = EventTargetKind::LumenLocalMut;
        out.action_name = "$lumen.local." + std::to_string(mutation_id);
        out.target_id = mutation_id;
        return out;
    }

    bool Empty() const noexcept
    {
        return kind == EventTargetKind::None;
    }

    bool operator==(const EventBinding &) const = default;
};

struct EventBindings {
    EventBinding click;
    EventBinding edit;
    EventBinding change;
    EventBinding commit;
    EventBinding hover_enter;
    EventBinding hover_leave;

    const EventBinding &Get(EventSlot slot) const noexcept
    {
        switch (slot) {
        case EventSlot::Click:
            return click;
        case EventSlot::Edit:
            return edit;
        case EventSlot::Change:
            return change;
        case EventSlot::Commit:
            return commit;
        case EventSlot::HoverEnter:
            return hover_enter;
        case EventSlot::HoverLeave:
            return hover_leave;
        case EventSlot::Count:
            return click;
        }
        return click;
    }

    EventBinding &Get(EventSlot slot) noexcept
    {
        switch (slot) {
        case EventSlot::Click:
            return click;
        case EventSlot::Edit:
            return edit;
        case EventSlot::Change:
            return change;
        case EventSlot::Commit:
            return commit;
        case EventSlot::HoverEnter:
            return hover_enter;
        case EventSlot::HoverLeave:
            return hover_leave;
        case EventSlot::Count:
            return click;
        }
        return click;
    }

    const EventBinding &PrimaryAction() const noexcept
    {
        if (!click.Empty()) {
            return click;
        }
        if (!edit.Empty()) {
            return edit;
        }
        if (!commit.Empty()) {
            return commit;
        }
        return change;
    }

    bool HasAny() const noexcept
    {
        return !click.Empty() || !edit.Empty() || !change.Empty() || !commit.Empty() ||
               !hover_enter.Empty() || !hover_leave.Empty();
    }

    bool operator==(const EventBindings &) const = default;
};

} // namespace prism::runtime
