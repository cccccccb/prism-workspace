#include "prism/runtime/theme_tokens.hpp"
#include "scene_p.hpp"
#include <stdexcept>

namespace prism::runtime {
bool Scene::HasModel(std::string_view name) const
{
    return model_slots_.contains(name);
}

bool Scene::AcceptsModel(std::string_view name, const PropertyValue &value) const
{
    const auto found = model_slots_.find(name);
    if (found == model_slots_.end()) {
        return true;
    }
    for (const auto *slot : found->second) {
        for (const auto &constraint : slot->constraints) {
            if (!constraint.Accepts(value)) {
                return false;
            }
        }
    }
    return true;
}

BindingValues Scene::MergedModels(const BindingValues &updates) const
{
    auto values = model_values_;
    for (const auto &[name, value] : updates) {
        values.insert_or_assign(name, value);
    }
    return values;
}

void Scene::InitializeNodeModels(Blueprint &blueprint)
{
    if (blueprint.model_contract && std::find(model_contracts_.begin(), model_contracts_.end(),
                                              blueprint.model_contract) == model_contracts_.end()) {
        const auto &contract = *blueprint.model_contract;
        model_contracts_.push_back(blueprint.model_contract);
        for (const auto &slot : contract.slots) {
            model_slots_[slot.name].push_back(&slot);
        }
        for (const auto &slot : contract.slots) {
            if (!model_values_.contains(slot.name)) {
                if (!slot.initial) {
                    throw std::invalid_argument("Missing required component model: " + slot.name);
                }
                model_values_.emplace(slot.name, *slot.initial);
            }
            if (!AcceptsModel(slot.name, model_values_.at(slot.name))) {
                throw std::invalid_argument("Component model violates its contract: " + slot.name);
            }
        }
        for (const auto &reference : contract.theme) {
            const auto value = theme_ ? ResolveThemeToken(*theme_, reference.name) : std::nullopt;
            if (!value || !reference.constraint.Accepts(*value)) {
                throw std::invalid_argument("Component theme parameter violates its contract: " +
                                            reference.name);
            }
        }
    }

    for (const auto &binding : blueprint.bindings) {
        if (!HasModel(binding.name)) {
            continue;
        }
        const auto &value = model_values_.at(binding.name);
        std::erase_if(blueprint.properties, [&binding](const PropertyAssignment &assignment) {
            return assignment.id == binding.target;
        });
        blueprint.properties.push_back({binding.target, value});
    }
}
} // namespace prism::runtime
