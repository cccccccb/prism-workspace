#include "../prism/runtime/scene_p.hpp"
#include "prism/runtime/region_transaction.hpp"
#include "support/region_transactions.hpp"
#include <cassert>
#include <chrono>
#include <set>
#include <type_traits>
#include <utility>

using namespace prism;
using namespace prism::runtime;

namespace {
static_assert(std::is_same_v<decltype(std::declval<Scene &>().Find(contracts::NodeId{})),
                             const Scene::Node *>);
static_assert(
    std::is_same_v<
        decltype(std::declval<Scene &>().Children(std::declval<const Scene::Node &>()).front()),
        const Scene::Node *>);
static_assert(
    std::is_same_v<decltype(std::declval<Scene &>().EditNode(contracts::NodeId{})), Scene::Node *>);
static_assert(
    std::is_invocable_v<decltype(&Scene::ValidateSliderTree), const Scene &, const Scene::Node &>);
static_assert(!std::is_invocable_v<decltype(&Scene::EditNode), const Scene &, contracts::NodeId>);

ShapedText Shape(std::string_view text, double size)
{
    return {{}, text.size() * size / 2, size};
}

Blueprint Box(std::string region = {}, std::size_t children = 0)
{
    Blueprint box;
    box.region = std::move(region);
    box.properties = {{DslProperty::Width, 100.0}, {DslProperty::Height, 60.0}};
    box.children.resize(children);
    return box;
}

Blueprint Root()
{
    auto root = Box();
    root.children = {Box("retained"), Box("slot", 3)};
    return root;
}

void CheckSubtree(const Scene &scene, const Scene::Node &node, std::set<std::uint32_t> &seen)
{
    assert(seen.insert(node.id.index).second);
    assert(scene.nodes_.at(node.id.index) == &node);
    assert(scene.node_owners_.at(node.id.index).get() == &node);
    for (const auto *child : scene.Children(node)) {
        assert(scene.Parent(*child) == &node);
        CheckSubtree(scene, *child, seen);
    }
}

void CheckStorage(const Scene &scene)
{
    std::set<std::uint32_t> seen;
    CheckSubtree(scene, *scene.root_, seen);
    assert(seen.size() == scene.node_count_);
    assert(scene.nodes_.size() == scene.node_owners_.size());
    for (std::size_t slot = 0; slot < scene.nodes_.size(); ++slot) {
        assert(scene.nodes_[slot] == scene.node_owners_[slot].get());
        assert(bool(scene.nodes_[slot]) == seen.contains(slot));
    }
}

void CheckTopologySnapshots()
{
    NodeTopology frozen;
    const contracts::NodeId parent{1, 3};
    const contracts::NodeId first{2, 3};
    const contracts::NodeId second{4, 8};
    {
        NodeTopology editable;
        editable.SetParent(parent);
        editable.AppendChild(first);
        frozen = editable;
        assert(&frozen.Children() == &editable.Children());
        editable.AppendChild(second);
        assert(frozen.Children() == std::vector{first});
        editable.SetParent(second);
        assert(frozen.Parent() == parent);
        auto before_clear = editable;
        editable.ClearChildren();
        assert(editable.Children().empty());
        assert(before_clear.Children() == (std::vector{first, second}));
        assert(before_clear.Parent() == second);
    }
    assert(frozen.Parent() == parent && frozen.Children() == std::vector{first});
}

void CheckIndependentLifetime()
{
    auto scene = std::make_unique<Scene>(Root(), Shape);
    CheckStorage(*scene);
    const auto child = scene->RegionId("slot");
    std::weak_ptr<const NodeDescriptor> descriptor = scene->Find(child)->Content().descriptor;
    const auto root_slot = scene->RootId().index;
    scene->root_ = nullptr;
    scene->nodes_[root_slot] = nullptr;
    scene->node_owners_[root_slot].reset();
    // Removing a topology parent no longer recursively destroys its children.
    assert(!descriptor.expired() && scene->Find(child));
    scene.reset();
    assert(descriptor.expired());
}

void CheckPublicationAndCancellation()
{
    Scene scene(Root(), Shape);
    const auto retained = scene.RegionId("retained");
    const auto *retained_address = scene.Find(retained);
    for (const auto count : {20U, 1U, 40U, 0U, 7U}) {
        CheckStorage(scene);
        const auto *old = scene.Children(*scene.Find(scene.RegionId("slot"))).front();
        std::weak_ptr<const NodeDescriptor> removed = old->Content().descriptor;
        const RegionUpdate update{"slot", Box("payload", count)};
        auto winner = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
        auto loser = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
        CheckStorage(*winner->candidate_);
        CheckStorage(*loser->candidate_);
        assert(&winner->candidate_->root_->topology.Children() ==
               &scene.root_->topology.Children());
        assert(winner->candidate_->Children(*winner->candidate_->root_).front() !=
               scene.Children(*scene.root_).front());
        assert(winner->candidate_->Children(*winner->candidate_->root_).front()->id ==
               scene.Children(*scene.root_).front()->id);
        const auto slot = scene.RegionId("slot");
        auto old_topology = scene.Find(slot)->topology;
        assert(&old_topology.Children() != &winner->candidate_->Find(slot)->topology.Children());
        const auto next = winner->RegionId("payload");
        const auto losing = loser->RegionId("payload");
        const auto *next_address = winner->candidate_->Find(next);
        std::weak_ptr<const NodeDescriptor> cancelled =
            loser->candidate_->Find(losing)->Content().descriptor;
        assert(scene.CommitRegions(*winner, {}));
        CheckStorage(scene);
        assert(scene.Find(retained) == retained_address);
        assert(scene.Find(next) == next_address);
        assert(removed.expired());
        for (const auto id : old_topology.Children()) {
            assert(!scene.Find(id));
        }
        assert(!scene.CommitRegions(*loser, {}));
        loser.reset();
        assert(cancelled.expired());
        assert(scene.Find(next) == next_address);
    }
}

void CheckReadOnlySliderValidation()
{
    auto root = Root();
    Blueprint slider;
    slider.kind = Kind::Slider;
    slider.properties = {{DslProperty::Action, std::string("volume")},
                         {DslProperty::Minimum, 10.0},
                         {DslProperty::Maximum, 20.0}};
    for (const auto *part : {"track", "fill", "thumb"}) {
        Blueprint visual;
        visual.kind = Kind::Visual;
        visual.properties = {{DslProperty::SliderPart, std::string(part)},
                             {DslProperty::Width, 16.0},
                             {DslProperty::Height, 4.0}};
        slider.children.push_back(std::move(visual));
    }
    root.children.front().children.push_back(std::move(slider));
    Scene scene(std::move(root), Shape);
    const auto id = scene.Children(*scene.Find(scene.RegionId("retained"))).front()->id;
    const auto *content = &scene.Find(id)->Content();
    assert(content->value == 10);
    const RegionUpdate update{"slot", Box("payload")};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    const Scene &view = *prepared->candidate_;
    assert(&view.Find(id)->Content() == content);
    view.ValidateSliderTree(*view.root_);
    assert(&view.Find(id)->Content() == content);
    assert(scene.SetProperty(id, DslProperty::Value, 15.0));
    scene.ValidateSliderTree(*scene.root_);
    assert(scene.Find(id)->Content().value == 15);
    assert(view.Find(id)->Content().value == 10);
}

void CheckViewResolution()
{
    Scene scene(Root(), Shape);
    const auto retained = scene.RegionId("retained");
    const auto slot = scene.RegionId("slot");
    const auto *removed = scene.Children(*scene.Find(slot)).front();
    const RegionUpdate update{"slot", Box("payload")};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    auto &view = *prepared->candidate_;
    const auto *base = scene.Find(retained);

    // The same retained relationship record is resolved by the selected view,
    // not by a Scene pointer carried by that record.
    assert(view.Parent(*base) == view.root_);
    assert(view.Parent(*base) != scene.root_);
    assert(view.Children(*scene.root_).front() == view.Find(retained));
    assert(scene.Children(*view.root_).front() == base);
    assert(view.DescendantOf(base, *scene.root_));
    assert(!view.DescendantOf(removed, *scene.root_));
    assert(!view.Find(removed->id));
    assert(!view.EditNode(removed->id));
    const auto read = view.Children(*view.root_);
    const auto write = view.MutableChildren(*view.root_);
    assert(read.size() == write.size());
    assert(*read.rbegin() == view.Find(slot));
    assert(read.back() == write.back());
    auto last = read.end();
    --last;
    assert(*last == read.back());

    // A write explicitly resolved in the candidate must not target the source.
    assert(view.SetProperty(view.EditNode(retained)->id, DslProperty::Width, 125.0));
    assert(base->Content().style.width == 100);
    assert(view.Find(retained)->Content().style.width == 125);
    assert(scene.CommitRegions(*prepared, {}));
    assert(scene.Find(retained) == base);
    assert(scene.Parent(*scene.Find(scene.RegionId("payload"))) == scene.Find(slot));
}

void CheckContentIsolation()
{
    auto blueprint = Root();
    blueprint.children.front().bindings.push_back({"width", DslProperty::Width});
    Scene scene(std::move(blueprint), Shape);
    scene.SetViewport({640, 480});
    assert(scene.Build({1}));
    const auto retained = scene.RegionId("retained");
    const auto *base = &scene.Find(retained)->Content();
    const RegionUpdate update{"slot", Box("payload")};
    auto first = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    auto second = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    assert(&first->candidate_->Find(retained)->Content() == base);
    assert(&second->candidate_->Find(retained)->Content() == base);
    assert(first->PrepareLayout(scene, {}));
    assert(&first->candidate_->Find(retained)->Content() == base);
    assert(first->SetBinding(scene, "width", 120.0));
    assert(&first->candidate_->Find(retained)->Content() != base);
    assert(first->candidate_->Find(retained)->Content().style.width == 120);
    assert(base->style.width == 100);
    assert(&second->candidate_->Find(retained)->Content() == base);
    first.reset();
    assert(&scene.Find(retained)->Content() == base);
    assert(second->PrepareLayout(scene, {}));
    assert(scene.CommitRegions(*second, {}));
    // Layout projection, validation Build and publication must not write an
    // unchanged retained record just to copy the same values back into it.
    assert(&scene.Find(retained)->Content() == base);

    auto stale = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    assert(scene.SetProperty(retained, DslProperty::Width, 140.0));
    assert(&scene.Find(retained)->Content() != base);
    assert(stale->candidate_->Find(retained)->Content().style.width == 100);
    assert(!scene.CommitRegions(*stale, {}));
    stale.reset();
    assert(scene.Find(retained)->Content().style.width == 140);
}

void CheckContentLifetime()
{
    Scene::Node retained;
    {
        Scene scene(Root(), Shape);
        retained.ShareContent(*scene.Find(scene.RegionId("retained")));
    }
    assert(retained.Content().region == "retained");
    assert(retained.Content().style.width == 100);
    Scene::Node other;
    other.ShareContent(retained);
    other.EditContent().style.width = 200;
    assert(retained.Content().style.width == 100);
    retained.SwapContent(other);
    assert(retained.Content().style.width == 200);
    assert(other.Content().style.width == 100);
}

void CheckFailedPartialPreparation()
{
    Scene scene(Root(), Shape);
    auto content = Box("payload", 1);
    content.children.front().properties.push_back({DslProperty::Width, -1.0});
    const RegionUpdate update{"slot", std::move(content)};
    auto pending = scene.PrepareRegions(std::span(&update, 1), {}, true);
    const auto deadline = std::chrono::steady_clock::time_point::max();
    assert(!scene.AdvanceRegions(*pending, 4, deadline));
    const auto payload = pending->candidate_->RegionId("payload");
    assert(payload);
    std::weak_ptr<const NodeDescriptor> staged =
        pending->candidate_->Find(payload)->Content().descriptor;
    bool rejected = false;
    try {
        scene.AdvanceRegions(*pending, 1, deadline);
    } catch (const std::exception &) {
        rejected = true;
    }
    assert(rejected && pending->State() == RegionPreparationState::Failed);
    pending.reset();
    assert(staged.expired());
    CheckStorage(scene);
}
} // namespace

int main()
{
    CheckTopologySnapshots();
    CheckReadOnlySliderValidation();
    CheckViewResolution();
    CheckContentIsolation();
    CheckContentLifetime();
    CheckIndependentLifetime();
    CheckPublicationAndCancellation();
    CheckFailedPartialPreparation();
}
