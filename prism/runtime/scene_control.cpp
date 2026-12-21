#include "scene_p.hpp"

namespace prism::runtime {
ValueCancelReason Scene::ControlEditInvalidation(const ControlEdit &edit) const
{
    const auto *node = Find(edit.node);
    if (!node || !IsControlTarget(node->Content().kind) || !IsInteractive(node->id) ||
        InputAction(*node) != edit.action) {
        return ValueCancelReason::Unavailable;
    }
    if (ControlRevision(*node) != edit.event.revision) {
        return ValueCancelReason::Superseded;
    }
    if (IsChoiceOption(node->Content().kind)) {
        const auto *before = std::get_if<std::string>(&edit.event.before);
        const auto *value = std::get_if<std::string>(&edit.event.value);
        return before && value && Parent(*node)->Content().selected_key == *before &&
                       node->Content().option_key == *value
                   ? ValueCancelReason::None
                   : ValueCancelReason::Superseded;
    }
    if (node->Content().kind == Kind::Slider) {
        const auto *before = std::get_if<double>(&edit.event.before);
        return before && node->Content().value == *before ? ValueCancelReason::None
                                                          : ValueCancelReason::Superseded;
    }
    const auto *before = std::get_if<bool>(&edit.event.before);
    return before && node->Content().checked == *before ? ValueCancelReason::None
                                                        : ValueCancelReason::Superseded;
}

bool Scene::IsCurrentControlEdit(const ControlEdit &edit) const
{
    return ControlEditInvalidation(edit) == ValueCancelReason::None;
}

void Scene::CancelControlCapture(contracts::NodeId id) noexcept
{
    const auto *node = Find(id);
    if (!node || !IsControlTarget(node->Content().kind)) {
        return;
    }
    const auto *owner = IsChoiceOption(node->Content().kind) ? Parent(*node) : node;
    for (auto &pointer : input_state_->pointers) {
        const auto *captured = Find(pointer.captured);
        if (captured && (captured == owner || (IsChoiceOption(captured->Content().kind) &&
                                               Parent(*captured) == owner))) {
            pointer.captured = {};
            pointer.action.clear();
        }
    }
    std::erase_if(input_state_->keys, [this, owner](const InputState::KeyPress &key) {
        const auto *captured = Find(key.node);
        return captured && (captured == owner || (IsChoiceOption(captured->Content().kind) &&
                                                  Parent(*captured) == owner));
    });
}

std::optional<ControlEdit> Scene::CommitControl(const Activation &activation)
{
    auto *node = Find(activation.node);
    if (!node || !IsControlTarget(node->Content().kind) || !IsInteractive(node->id)) {
        return std::nullopt;
    }

    if (node->Content().kind == Kind::Slider) {
        return std::nullopt; // Continuous input is handled by the Slider stream.
    }
    auto *owner = EditNode(IsChoiceOption(node->Content().kind) ? Parent(*node)->id : node->id);
    ControlValue before = node->Content().checked;
    ControlValue proposed = !node->Content().checked;
    if (IsChoiceOption(node->Content().kind)) {
        if (owner->Content().selected_key == node->Content().option_key) {
            return std::nullopt;
        }
        before = owner->Content().selected_key;
        proposed = node->Content().option_key;
        if (!owner->runtime.control_session) {
            ChoiceDomain domain;
            for (const auto &option : Children(*owner)) {
                domain.keys.push_back(option->Content().option_key);
            }
            owner->runtime.control_session = std::make_unique<ControlValueSession>(
                std::move(domain), before, owner->runtime.control_revision);
        }
    } else if (!owner->runtime.control_session) {
        owner->runtime.control_session = std::make_unique<ControlValueSession>(
            BooleanDomain{}, before, owner->runtime.control_revision);
    }

    owner->runtime.control_session->Synchronize(before, owner->runtime.control_revision);
    const auto interaction = owner->runtime.control_session->Begin();
    auto event = owner->runtime.control_session->Commit(interaction, std::move(proposed));
    const EventBinding &binding =
        !owner->Content().events.commit.Empty()
            ? owner->Content().events.commit
            : (!owner->Content().events.change.Empty() ? owner->Content().events.change
                                                       : owner->Content().events.click);
    return ControlEdit{node->id, std::string(InputAction(*node)), std::move(*event), binding};
}
} // namespace prism::runtime
