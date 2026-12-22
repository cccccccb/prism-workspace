#include "scene_p.hpp"
#include <limits>

namespace prism::runtime {
bool Scene::HandleTextInput(const contracts::WindowEvent &event, InteractionResult &result,
                            const std::shared_ptr<const InputSnapshot> &snapshot, bool submitted)
{
    Node *node = nullptr;
    const auto *key = std::get_if<contracts::KeyEvent>(&event);
    const auto *text = std::get_if<contracts::TextInputEvent>(&event);
    const auto *button = std::get_if<contracts::PointerButtonEvent>(&event);
    const auto *motion = std::get_if<contracts::PointerMotionEvent>(&event);
    const auto *scroll = std::get_if<contracts::PointerScrollEvent>(&event);
    if (button || scroll) {
        const auto hit =
            InputHit(button ? button->position : scroll->position, snapshot, submitted);
        node = hit ? EditNode(hit->node) : nullptr;
    } else if (motion) {
        for (const auto &pointer : input_state_->pointers) {
            if (pointer.source == motion->source && pointer.captured) {
                node = EditNode(pointer.captured);
            }
        }
    } else if (key || text) {
        const auto seat = key ? key->source.seat : text->source.seat;
        if (const auto focused = ResolveSeatFocus(seat)) {
            node = EditNode(focused);
        }
    }
    if (!node ||
        (node->Content().kind != Kind::TextArea && node->Content().kind != Kind::TextField) ||
        !IsInteractive(node->id) || (submitted && !IsInteractive(node->id, snapshot.get()))) {
        return false;
    }
    auto &editor = node->runtime.editor;
    const auto before = editor.Text();
    if (button || motion) {
        if (button && button->button != contracts::PointerButton::Primary) {
            return true;
        }
        if (button) {
            HandleInputButton(*button, snapshot, submitted);
        }
        if (button && button->state == contracts::ButtonState::Released) {
            return true;
        }
        const auto point = button ? button->position : motion->position;
        const auto bounds = submitted ? snapshot->Find(node->id)->bounds : node->layout.bounds;
        const double x = point.x - bounds.x;
        const double y = point.y - bounds.y;
        double best = std::numeric_limits<double>::max();
        std::size_t offset = editor.Cursor();
        for (const auto &[index, cell] : node->runtime.text_cells) {
            const double dy = y < cell.y                 ? cell.y - y
                              : y > cell.y + cell.height ? y - cell.y - cell.height
                                                         : 0;
            const double distance = dy * 100000 + std::abs(x - cell.x);
            if (distance < best) {
                best = distance;
                offset = index;
            }
        }
        editor.Select(offset, motion != nullptr);
    } else if (scroll) {
        if (!std::isfinite(scroll->delta_x) || !std::isfinite(scroll->delta_y)) {
            return true;
        }
        editor.scroll_y = std::max(0.0, editor.scroll_y + scroll->delta_y * 3);
        editor.scroll_x = std::max(0.0, editor.scroll_x + scroll->delta_x * 3);
        editor.reveal = false;
    } else if (text) {
        if (node->Content().kind == Kind::TextField &&
            text->utf8.find_first_of("\r\n") != std::string::npos) {
            return true;
        }
        editor.Insert(text->utf8);
    } else if (key) {
        const auto hid = static_cast<contracts::HidKey>(key->physical_key);
        if (hid == contracts::HidKey::Tab || hid == contracts::HidKey::Escape) {
            return false;
        }
        if (key->state != contracts::ButtonState::Pressed) {
            return true;
        }
        if (key->modifiers.alt || key->modifiers.meta) {
            return true;
        }
        if (node->Content().kind == Kind::TextField && !key->modifiers.control &&
            !key->modifiers.shift &&
            (hid == contracts::HidKey::Enter || hid == contracts::HidKey::KeypadEnter)) {
            if (!node->Content().events.commit.Empty()) {
                result.activation = Activation{node->id, node->Content().events.commit.action_name,
                                               node->Content().events.commit};
            }
            return true;
        }
        if (key->modifiers.control &&
            (hid == contracts::HidKey::C || hid == contracts::HidKey::X)) {
            input_state_->clipboard = editor.Selection();
            if (hid == contracts::HidKey::X) {
                editor.Insert("");
            }
        } else if (key->modifiers.control && hid == contracts::HidKey::V) {
            if (node->Content().kind == Kind::TextArea ||
                input_state_->clipboard.find_first_of("\r\n") == std::string::npos) {
                editor.Insert(input_state_->clipboard);
            }
        } else {
            editor.Key(key->physical_key, key->modifiers.control, key->modifiers.shift,
                       node->Content().kind == Kind::TextArea);
        }
    }

    if (editor.Text() != before) {
        node->EditContent().text = editor.Text();
        node->EditContent().authored.SetResolved(DslProperty::Text, node->Content().text);
        ++transaction_revision_;
        const EventBinding edit_binding = !node->Content().events.edit.Empty()
                                              ? node->Content().events.edit
                                              : node->Content().events.click;
        result.text_edit = TextEdit{node->Content().action, node->Content().text, edit_binding};
    }
    ++node->revision;
    Invalidate(Dirty::Paint);
    result.changed = true;
    return true;
}
} // namespace prism::runtime
