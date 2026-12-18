#include "prism/runtime/scene_snapshot.hpp"
#include "scene_p.hpp"

#include <stdexcept>

namespace prism::runtime {
namespace {
bool DomainProperty(DslProperty property)
{
    return property == DslProperty::Minimum || property == DslProperty::Maximum ||
           property == DslProperty::Step || property == DslProperty::SliderPart;
}
} // namespace

bool Scene::ValidSliderAssignment(const Node &node, DslProperty property,
                                  const PropertyValue &value) const
{
    if (DomainProperty(property)) {
        return false; // Domain and part identity are fixed when the component is prepared.
    }
    if (property != DslProperty::Value) {
        return true;
    }
    const auto *number = std::get_if<double>(&value);
    if (!number || !std::isfinite(*number)) {
        return false;
    }
    if (node.Content().kind == Kind::Progress) {
        return *number >= 0 && *number <= 1;
    }
    return node.Content().kind != Kind::Slider ||
           (*number >= node.Content().number_domain.minimum &&
            *number <= node.Content().number_domain.maximum);
}

void Scene::ValidateSliderTree(const Node &node) const
{
    ValidateSliderNode(node);
    for (auto *child : Children(node)) {
        ValidateSliderTree(*child);
    }
}

void Scene::ValidateSliderNode(const Node &node) const
{
    for (const auto &binding : node.Content().descriptor->bindings) {
        if (DomainProperty(binding.target)) {
            throw std::invalid_argument("Slider domain/part cannot be bound");
        }
    }
    for (const auto &ref : node.Content().authored.ThemeRefs()) {
        if (DomainProperty(ref.target)) {
            throw std::invalid_argument("Slider domain/part cannot come from a theme");
        }
    }
    if (node.Content().slider_part != SliderPart::None &&
        (node.Content().kind != Kind::Visual || !Parent(node) ||
         Parent(node)->Content().kind != Kind::Slider || !Children(node).empty())) {
        throw std::invalid_argument("Slider part must be a direct leaf Visual of Slider");
    }
    if (node.Content().kind == Kind::Slider) {
        const auto &domain = node.Content().number_domain;
        if (domain.maximum <= domain.minimum || domain.step < 0) {
            throw std::invalid_argument("Slider requires minimum < maximum and step >= 0");
        }
        if (!ValidSliderAssignment(node, DslProperty::Value, node.Content().value)) {
            throw std::invalid_argument("Slider value outside its domain");
        }
        std::set<SliderPart> parts;
        for (const auto &child : Children(node)) {
            if (child->Content().kind != Kind::Visual ||
                (child->Content().slider_part != SliderPart::None &&
                 !parts.insert(child->Content().slider_part).second)) {
                throw std::invalid_argument("Slider requires unique decorative parts");
            }
            if (child->Content().slider_part != SliderPart::None &&
                (child->Content().style.height <= 0 ||
                 (child->Content().slider_part == SliderPart::Thumb &&
                  child->Content().style.width <= 0))) {
                throw std::invalid_argument("Slider parts need explicit height and thumb width");
            }
        }
        if (parts != std::set<SliderPart>{SliderPart::Track, SliderPart::Fill, SliderPart::Thumb}) {
            throw std::invalid_argument("Slider requires track, fill and thumb Visuals");
        }
    }
    if (node.Content().kind == Kind::Progress &&
        (node.Content().value < 0 || node.Content().value > 1)) {
        throw std::invalid_argument("Progress value must be within 0..1");
    }
}

contracts::LogicalRect Scene::SliderTrack(const Node &node) const
{
    return SliderTrack(node, node.layout.bounds);
}

contracts::LogicalRect Scene::SliderTrack(const Node &node, contracts::LogicalRect bounds) const
{
    const double px = node.Content().style.padding_x < 0 ? node.Content().style.padding
                                                         : node.Content().style.padding_x;
    const double py = node.Content().style.padding_y < 0 ? node.Content().style.padding
                                                         : node.Content().style.padding_y;
    const double width = std::max(0.0, bounds.width - 2 * px);
    const double height = std::max(0.0, bounds.height - 2 * py);
    double thumb_width = 0;
    for (const auto &child : Children(node)) {
        if (child->Content().slider_part == SliderPart::Thumb) {
            thumb_width = std::min(width, child->Content().style.width);
        }
    }
    return {bounds.x + px + thumb_width / 2, bounds.y + py + height / 2,
            std::max(0.0, width - thumb_width), height};
}

double Scene::SliderPresentedValue(const Node &node) const
{
    for (const auto &stream : input_state_->sliders) {
        if (stream.node == node.id && !stream.terminal) {
            return std::get<double>(stream.session.PresentedValue());
        }
    }
    return node.Content().value;
}

void Scene::ApplySliderVisualsNode(SceneSnapshot &snapshot, const Node *node) const
{
    if (!node || node->Content().kind != Kind::Slider || !IsVisible(*node)) {
        return;
    }
    const auto &slider = snapshot.Get(node->id);
    if (!slider.style.visible) {
        return;
    }
    const auto track = SliderTrack(*node, slider.bounds);
    const auto &domain = node->Content().number_domain;
    const double fraction = std::clamp((SliderPresentedValue(*node) - domain.minimum) /
                                           (domain.maximum - domain.minimum),
                                       0.0, 1.0);
    for (const auto &child : Children(*node)) {
        if (child->Content().slider_part == SliderPart::None) {
            continue;
        }
        auto &part = snapshot.Get(child->id);
        const double height = std::min(track.height, child->Content().style.height);
        const double px = node->Content().style.padding_x < 0 ? node->Content().style.padding
                                                              : node->Content().style.padding_x;
        const double width =
            std::min(std::max(0.0, slider.bounds.width - 2 * px), child->Content().style.width);
        if (child->Content().slider_part == SliderPart::Thumb) {
            part.bounds = {track.x + track.width * fraction - width / 2, track.y - height / 2,
                           width, height};
        } else {
            part.bounds = {track.x, track.y - height / 2,
                           child->Content().slider_part == SliderPart::Fill ? track.width * fraction
                                                                            : track.width,
                           height};
        }
    }
}

void Scene::ApplySliderVisuals(SceneSnapshot &snapshot) const
{
    for (const auto *node : nodes_) {
        ApplySliderVisualsNode(snapshot, node);
    }
}
} // namespace prism::runtime
