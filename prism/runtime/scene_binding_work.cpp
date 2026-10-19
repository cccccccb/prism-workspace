#include "scene_binding_work_p.hpp"
#include "scene_p.hpp"
#include <stdexcept>

namespace prism::runtime {
bool Scene::AdvanceBindingProjection(BindingProjection &work)
{
    using Phase = BindingProjection::Phase;
    if (work.phase == Phase::Done) {
        return true;
    }
    if (work.phase == Phase::Tooltips) {
        if (AdvanceGlobalValidation(work.tooltips)) {
            work.phase = Phase::Done;
        }
        return work.phase == Phase::Done;
    }
    if (work.phase == Phase::ApplyTargets) {
        if (work.cursor < work.targets.size()) {
            const auto &change = work.targets[work.cursor++];
            SetPropertyAt(change.node, change.property, *change.value, AnimationNowNs());
        } else {
            work.phase = Phase::Tooltips;
        }
        return false;
    }
    if (work.entry == work.values.end()) {
        work.entry = work.values.begin();
        work.target = 0;
        work.constraint = 0;
        work.phase = static_cast<Phase>(static_cast<unsigned>(work.phase) + 1);
        return false;
    }

    const auto &[name, value] = *work.entry;
    if (work.phase == Phase::Models) {
        const auto slots = model_slots_.find(name);
        if (slots != model_slots_.end() && work.target < slots->second.size()) {
            const auto &constraints = slots->second[work.target]->constraints;
            if (work.constraint < constraints.size()) {
                if (!constraints[work.constraint++].Accepts(value)) {
                    throw std::invalid_argument("Invalid mounted binding value: " + name);
                }
            } else {
                work.constraint = 0;
                ++work.target;
            }
            return false;
        }
    } else if (work.phase == Phase::Targets) {
        const auto targets = bindings_.find(name);
        if (targets != bindings_.end() && work.target < targets->second.size()) {
            const auto &target = targets->second[work.target++];
            const auto *node = Find(target.node);
            const auto *property = node ? NodeProperty(*node, target.property) : nullptr;
            if (!property || !(property->sources & SourceBit(ValueSource::Model)) ||
                !CanSetNodeProperty(*node, target.property, value)) {
                throw std::invalid_argument("Invalid mounted binding target: " + name);
            }
            work.targets.push_back({target.node, target.property, &value});
            return false;
        }
    } else if (HasModel(name)) {
        auto &current = model_values_.at(name);
        if (current != value) {
            current = value;
            ++transaction_revision_;
        }
    }
    ++work.entry;
    work.target = 0;
    work.constraint = 0;
    return false;
}
} // namespace prism::runtime
