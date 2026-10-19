#include "../prism/runtime/scene_build_p.hpp"
#include "../prism/runtime/scene_global_validation_p.hpp"
#include "../prism/runtime/scene_p.hpp"
#include "../prism/runtime/scene_region_p.hpp"
#include "../prism/runtime/scene_text_preparation_p.hpp"
#include "prism/runtime/region_transaction.hpp"
#include "prism/runtime/scene_snapshot.hpp"
#include "support/region_transactions.hpp"
#include <cassert>
#include <chrono>
#include <iostream>
#include <limits>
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
    const auto *owned = scene.node_owners_.at(node.id.index).get();
    assert(owned ? owned == &node : scene.node_views_ && scene.node_views_->Find(node.id) == &node);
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
        if (scene.node_owners_[slot]) {
            assert(scene.nodes_[slot] == scene.node_owners_[slot].get());
        }
        assert(bool(scene.nodes_[slot]) == seen.contains(slot));
    }
}

std::size_t WritableNodes(const Scene &scene)
{
    return std::count_if(scene.node_owners_.begin(), scene.node_owners_.end(),
                         [](const auto &node) { return bool(node); });
}

void CheckDemandDrivenNodes()
{
    auto blueprint = Root();
    blueprint.children.front().children.resize(96);
    auto source = std::make_unique<Scene>(std::move(blueprint), Shape);
    const auto retained = source->RegionId("retained");
    const auto child = source->Children(*source->Find(retained))[40]->id;
    const auto sibling = source->Children(*source->Find(retained))[41]->id;
    const RegionUpdate update{"slot", Box("payload")};
    auto first = tests::PrepareReadyForTest(*source, std::span(&update, 1), {}, true);
    auto second = tests::PrepareReadyForTest(*source, std::span(&update, 1), {}, true);
    auto &view = *first->candidate_;
    CheckStorage(view);
    // Root, replaced boundary and newly constructed payload are writable.
    // Read-only validation and traversal must not promote unrelated nodes.
    assert(WritableNodes(view) == 3);
    assert(view.node_count_ == 100);
    const auto *read = view.Find(child);
    const auto *other = view.Find(sibling);
    assert(read == view.node_views_->Find(child));
    assert(read != source->Find(child) && read != second->candidate_->Find(child));
    assert(view.Parent(*read)->id == retained);
    assert(view.Children(*view.Find(retained))[40] == read);
    (void)first->ReferencedImages();
    assert(!view.SetProperty(retained, DslProperty::Width, 100.0));
    assert(!view.SetEnabled(retained, true));
    assert(WritableNodes(view) == 3);

    auto *write = view.EditNode(child);
    assert(write != read && view.Find(child) == write);
    assert(view.EditNode(child) == write && WritableNodes(view) == 4);
    write->layout.scroll_offset = 12;
    ++write->revision;
    assert(read->layout.scroll_offset == 0 && read->revision == 1);
    assert(second->candidate_->Find(child)->layout.scroll_offset == 0);
    assert(source->Find(child)->layout.scroll_offset == 0);
    assert(view.Find(sibling) == other && !view.node_owners_[sibling.index]);
    assert(!view.EditNode({child.index, child.generation + 1}));
    assert(WritableNodes(view) == 4);

    // Neither projection owns or borrows the source Scene or its live sessions.
    source.reset();
    second.reset();
    CheckStorage(view);
    assert(view.Find(child)->layout.scroll_offset == 12);
    assert(view.Find(sibling) == other);
    assert(view.Find(retained)->Content().region == "retained");
}

void CheckReadOnlyPublicationPlan()
{
    auto blueprint = Root();
    blueprint.children.front().children.resize(96);
    Scene scene(std::move(blueprint), Shape);
    const auto retained = scene.RegionId("retained");
    const auto *live = scene.Find(retained);
    const auto revision = live->revision;
    const RegionUpdate update{"slot", Box("payload")};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    auto &candidate = *prepared->candidate_;
    prepared->BeginValidation(scene, {});
    while (prepared->publication_validation_->phase ==
           PreparedRegionTransaction::PublicationValidation::Phase::Capture) {
        prepared->AdvanceValidation(scene, 1, std::chrono::steady_clock::time_point::max());
    }
    assert(prepared->publication_validation_->live.size() == 99 && WritableNodes(candidate) == 3);
    while (!prepared->AdvanceValidation(scene, 1, std::chrono::steady_clock::time_point::max())) {
    }
    const auto &changes = prepared->publication_validation_->changed;
    assert(changes.size() == 1 && changes.front() == scene.RegionId("slot"));
    assert(WritableNodes(candidate) == 3 && !candidate.node_owners_[retained.index]);

    assert(prism::tests::CommitRegionsForTest(scene, *prepared, {}));
    CheckStorage(scene);
    assert(scene.Find(retained) == live && live->revision == revision);
    assert(scene.RegionId("payload"));
}

void CheckPublicationRefreshesPromotedViews()
{
    auto blueprint = Root();
    blueprint.children.front().children.resize(4);
    Scene scene(std::move(blueprint), Shape);
    const auto retained = scene.RegionId("retained");
    const auto text = scene.Children(*scene.Find(retained))[0]->id;
    const auto geometry = scene.Children(*scene.Find(retained))[1]->id;
    const auto shaping = scene.Children(*scene.Find(retained))[2]->id;
    const auto untouched = scene.Children(*scene.Find(retained))[3]->id;
    const RegionUpdate update{"slot", Box("payload")};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    auto &candidate = *prepared->candidate_;
    prepared->BeginValidation(scene, {});
    while (prepared->publication_validation_->phase ==
           PreparedRegionTransaction::PublicationValidation::Phase::Capture) {
        prepared->AdvanceValidation(scene, 1, std::chrono::steady_clock::time_point::max());
    }
    const auto *old_text = candidate.Find(text);
    const auto *old_geometry = candidate.Find(geometry);
    const auto revision = scene.Find(untouched)->revision;

    // Model the writes performed by binding/layout validation after pairing.
    auto *changed_text = candidate.EditNode(text);
    changed_text->EditContent().style.width = 150;
    auto *changed_geometry = candidate.EditNode(geometry);
    changed_geometry->layout.bounds.width = 17;
    candidate.EditNode(shaping)->layout.SetShape(Shape("prepared", 12));
    assert(old_geometry->layout.bounds.width == 0);
    assert(changed_text != old_text && changed_geometry != old_geometry);
    while (!prepared->AdvanceValidation(scene, 1, std::chrono::steady_clock::time_point::max())) {
    }
    const auto &changes = prepared->publication_validation_->changed;
    assert(changes.size() == 4 && WritableNodes(candidate) == 6);
    assert(!candidate.node_owners_[untouched.index]);
    for (const auto &[source, projected] : prepared->publication_validation_->pairs) {
        assert(!source && !projected);
    }

    assert(prism::tests::CommitRegionsForTest(scene, *prepared, {}));
    CheckStorage(scene);
    assert(scene.Find(text)->Content().style.width == 150);
    assert(scene.Find(geometry)->layout.bounds.width == 17);
    assert(scene.Find(shaping)->layout.Shape().width == Shape("prepared", 12).width);
    assert(scene.Find(untouched)->revision == revision);
}

void CheckBindingPromotionDuringCommit()
{
    auto blueprint = Root();
    blueprint.children.front().bindings = {{"retained_width", DslProperty::Width}};
    Scene scene(std::move(blueprint), Shape);
    const auto retained = scene.RegionId("retained");
    const auto *live = scene.Find(retained);
    const auto revision = live->revision;
    const RegionUpdate update{"slot", Box("payload")};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    assert(!prepared->candidate_->node_owners_[retained.index]);
    assert(prism::tests::CommitRegionsForTest(scene, *prepared, {{"retained_width", 175.0}}));
    CheckStorage(scene);
    assert(scene.Find(retained) == live);
    assert(live->Content().style.width == 175 && live->revision == revision + 1);
}

void CheckLayoutWritebackIsolation()
{
    auto blueprint = Root();
    blueprint.children.front().children.resize(64);
    Scene scene(std::move(blueprint), Shape);
    scene.SetViewport({400, 300});
    scene.ResolveLayout();
    const auto retained = scene.RegionId("retained");
    const auto leaf = scene.Children(*scene.Find(retained))[30]->id;
    ShapedText shaped{{{7, {2, 3}}}, 10, 12};
    scene.EditNode(leaf)->layout.SetShape(shaped);
    const auto *shared_shape = &scene.Find(leaf)->layout.Shape();
    const RegionUpdate update{"slot", Box("payload")};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    auto &candidate = *prepared->candidate_;
    auto snapshot = candidate.CaptureSnapshot(Scene::SnapshotMode::Resolved);
    candidate.ApplyResolvedLayout(snapshot);
    assert(WritableNodes(candidate) == 3);
    assert(&candidate.Find(leaf)->layout.Shape() == shared_shape);

    snapshot.Get(leaf).bounds.x += 5;
    candidate.ApplyResolvedLayout(snapshot);
    assert(WritableNodes(candidate) == 4);
    assert(&candidate.Find(leaf)->layout.Shape() == shared_shape);
    assert(candidate.Find(leaf)->layout.bounds.x != scene.Find(leaf)->layout.bounds.x);
    // Equal metrics do not imply equal glyph identity or glyph position.
    snapshot.Get(leaf).shaped.glyphs.front().glyph_index = 9;
    snapshot.Get(leaf).shaped.glyphs.front().origin.x += 1;
    candidate.ApplyResolvedLayout(snapshot);
    const auto *updated_shape = &candidate.Find(leaf)->layout.Shape();
    assert(updated_shape != shared_shape && updated_shape->glyphs.front().glyph_index == 9);
    assert(shared_shape->glyphs.front().glyph_index == 7);
    candidate.ApplyResolvedLayout(snapshot);
    assert(&candidate.Find(leaf)->layout.Shape() == updated_shape);

    snapshot.Get(retained).scroll_content_height += 25;
    snapshot.Get(retained).scroll_offset = 3;
    candidate.ApplyResolvedLayout(snapshot);
    assert(WritableNodes(candidate) == 5);
    assert(candidate.Find(retained)->layout.scroll_offset == 3);
    assert(scene.Find(retained)->layout.scroll_offset == 0);
}

void CheckBudgetedCandidateLayout()
{
    Scene scene(Root(), Shape);
    scene.SetViewport({400, 300});
    scene.ResolveLayout();
    const auto retained = scene.RegionId("retained");
    const auto bounds = scene.Bounds(retained);
    const RegionUpdate update{"slot", Box("payload", 20)};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    prepared->BeginLayout(scene, {});
    assert(prepared->LayoutPending() && !prepared->LayoutReady());
    assert(!prism::tests::CommitRegionsForTest(scene, *prepared, {}));
    bool rejected = false;
    try {
        (void)prepared->RegionId("payload");
    } catch (const std::logic_error &) {
        rejected = true;
    }
    assert(rejected);
    rejected = false;
    try {
        prepared->SetBinding(scene, "unused", true);
    } catch (const std::logic_error &) {
        rejected = true;
    }
    assert(rejected);
    using Phase = PreparedRegionTransaction::LayoutPreparation::Phase;
    std::set<Phase> phases;
    const auto forever = std::chrono::steady_clock::time_point::max();
    std::size_t turns{};
    while (!prepared->LayoutReady()) {
        phases.insert(prepared->layout_preparation_->phase);
        const auto before = prepared->CompletedWork();
        assert(!prepared->AdvanceLayout(scene, 0, forever));
        assert(!prepared->AdvanceLayout(scene, 1, std::chrono::steady_clock::now()));
        assert(prepared->CompletedWork() == before);
        prepared->AdvanceLayout(scene, 1, forever);
        assert(prepared->CompletedWork() == before + 1);
        assert(scene.Bounds(retained) == bounds && !scene.RegionId("payload"));
        assert(++turns < 1000);
    }
    const std::set expected{Phase::Bindings, Phase::Reconcile, Phase::Styles, Phase::Prepare,
                            Phase::Capture,  Phase::Compute,   Phase::Apply};
    assert(phases == expected && !prepared->LayoutPending());
    assert(prepared->candidate_->Bounds(retained) == bounds);
    assert(!prepared->candidate_->shaper_);
    assert(prism::tests::CommitRegionsForTest(scene, *prepared, {}));
    CheckStorage(scene);

    auto cancelled = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    cancelled->BeginLayout(scene, {});
    while (cancelled->layout_preparation_->phase != Phase::Apply) {
        cancelled->AdvanceLayout(scene, 1, forever);
    }
    const auto visible_payload = scene.RegionId("payload");
    cancelled.reset();
    assert(scene.RegionId("payload") == visible_payload);
    CheckStorage(scene);
}

void CheckExplicitPublicationValidation()
{
    Scene scene(Root(), Shape);
    scene.SetViewport({400, 300});
    const RegionUpdate update{"slot", Box("payload", 8)};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    const auto revision = scene.TransactionRevision();
    assert(!scene.CommitRegions(*prepared, {}));
    prepared->BeginValidation(scene, {});
    assert(!prepared->ValidationReady(scene, {}));
    bool rejected = false;
    try {
        prepared->SetBinding(scene, "unused", true);
    } catch (const std::logic_error &) {
        rejected = true;
    }
    assert(rejected);
    using Phase = PreparedRegionTransaction::PublicationValidation::Phase;
    std::set<Phase> phases;
    const auto forever = std::chrono::steady_clock::time_point::max();
    bool complete = false;
    std::size_t turns{};
    while (!complete) {
        phases.insert(prepared->publication_validation_->phase);
        const auto before = prepared->CompletedWork();
        assert(!prepared->AdvanceValidation(scene, 0, forever));
        assert(!prepared->AdvanceValidation(scene, 1, std::chrono::steady_clock::now()));
        assert(prepared->CompletedWork() == before);
        assert(!scene.CommitRegions(*prepared, {}));
        complete = prepared->AdvanceValidation(scene, 1, forever);
        assert(prepared->CompletedWork() == before + 1);
        assert(scene.TransactionRevision() == revision && !scene.RegionId("payload"));
        assert(++turns < 100000);
    }
    const std::set expected{Phase::Capture, Phase::Bindings, Phase::Viewport,     Phase::Build,
                            Phase::Expand,  Phase::Commands, Phase::Metrics,      Phase::Effects,
                            Phase::Input,   Phase::Retained, Phase::Replacements, Phase::Slots};
    assert(phases == expected && prepared->ValidationReady(scene, {}));
    const auto &plan = *prepared->publication_validation_;
    assert(!plan.added.empty() && !plan.removed.empty() && plan.replacements.size() == 1);
    for (const auto &[live, projected] : plan.pairs) {
        assert(!live && !projected); // No live addresses survive between owner turns.
    }
    // A new frozen reader shares reserved pages. Publishing into them would
    // mutate another transaction's snapshot, so the guard must reject it.
    auto reader = scene.node_records_->Fork();
    assert(!prepared->ValidationReady(scene, {}) && !scene.CommitRegions(*prepared, {}));
    assert(scene.TransactionRevision() == revision && !scene.RegionId("payload"));
    reader.reset();
    assert(prepared->ValidationReady(scene, {}));
    const auto root = scene.RootId();
    const auto old_bounds = scene.Find(root)->layout.bounds;
    scene.EditNode(root)->layout.bounds.width += 1;
    assert(!prepared->ValidationReady(scene, {}) && !scene.CommitRegions(*prepared, {}));
    scene.EditNode(root)->layout.bounds = old_bounds;
    assert(prepared->ValidationReady(scene, {}));
    assert(!prepared->ValidationReady(scene, {{"different", true}}));
    assert(!scene.CommitRegions(*prepared, {{"different", true}}));
    // Image readiness can change independently of transaction revision. Even a
    // private fixture update must invalidate validation before publication.
    const auto retained = scene.RegionId("retained");
    scene.EditNode(retained)->EditContent().image_ready = true;
    assert(scene.TransactionRevision() == revision);
    assert(!prepared->ValidationReady(scene, {}) && !scene.CommitRegions(*prepared, {}));
    prepared->BeginValidation(scene, {});
    while (!prepared->AdvanceValidation(scene, 8, forever)) {
    }
    assert(prepared->ValidationReady(scene, {}));
    assert(scene.CommitRegions(*prepared, {}));
    assert(scene.RegionId("payload"));
    CheckStorage(scene);
}

void CheckResolvedCandidateKeepsUnchangedNodes()
{
    Scene scene(Root(), Shape);
    scene.SetViewport({400, 300});
    scene.ResolveLayout();
    const auto retained = scene.RegionId("retained");
    const auto bounds = scene.Bounds(retained);
    const RegionUpdate update{"slot", Box("payload")};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    assert(prism::tests::PrepareLayoutForTest(*prepared, scene, {}));
    assert(prepared->candidate_->Bounds(retained) == bounds);
    assert(!prepared->candidate_->node_owners_[retained.index]);
    const auto input = prepared->CaptureInputSnapshot(scene);
    assert(prepared->CaptureInputSnapshot(scene) == input);
    assert(!prepared->candidate_->node_owners_[retained.index]);
    assert(prism::tests::CommitRegionsForTest(scene, *prepared, {}));
    CheckStorage(scene);
}

void CheckTextGeometryWriteback()
{
    auto blueprint = Root();
    blueprint.children.front().children.push_back(Box());
    auto &field = blueprint.children.front().children.front();
    field.kind = Kind::TextField;
    field.properties.push_back({DslProperty::Text, std::string("abc")});
    field.properties.push_back({DslProperty::Action, std::string("edit")});
    field.properties.push_back({DslProperty::Padding, 4.0});
    Scene scene(std::move(blueprint), Shape);
    const auto id = scene.Children(*scene.Find(scene.RegionId("retained"))).front()->id;
    scene.EditNode(id)->runtime.editor.reveal = false;
    const RegionUpdate update{"slot", Box("payload")};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    auto &candidate = *prepared->candidate_;
    const PreparedRegionTransaction::ShapingScope scope(*prepared, scene);
    SnapshotNode item;
    // Unlaid-out clipped geometry has no cells and no editor state to publish.
    candidate.PrepareTextVisual(*candidate.Find(id), item);
    assert(!candidate.node_owners_[id.index]);
    auto *node = candidate.EditNode(id);
    node->layout.bounds = {0, 0, 200, 60};
    candidate.PrepareTextVisual(*node, item);
    assert(!node->runtime.text_cells.empty());
    const auto cells = node->runtime.text_cells;
    const auto *storage = node->runtime.text_cells.data();
    const auto caret = item.text_caret;
    candidate.PrepareTextVisual(*node, item);
    assert(node->runtime.text_cells.data() == storage && node->runtime.text_cells == cells);
    assert(item.text_caret == caret);
    node->runtime.editor.Select(0);
    node->runtime.editor.Select(2, true);
    candidate.PrepareTextVisual(*node, item);
    assert(!item.text_selection.empty());
    const auto selection = item.text_selection;
    candidate.PrepareTextVisual(*node, item);
    assert(item.text_selection == selection); // Reusing an output never appends stale rectangles.
    assert(node->runtime.text_cells.data() == storage);
    assert(scene.Find(id)->runtime.text_cells.empty());
}

void CheckClippedTextGeometry()
{
    Blueprint field;
    field.kind = Kind::TextArea;
    field.properties = {{DslProperty::Text, std::string("a\nb\nc\nd\ne")},
                        {DslProperty::Action, std::string("edit")},
                        {DslProperty::Padding, 0.0},
                        {DslProperty::Font, 10.0},
                        {DslProperty::LineHeight, 10.0}};
    Scene scene(std::move(field), Shape);
    auto *node = scene.EditNode(scene.RootId());
    node->layout.bounds = {0, 0, 100, 10};
    node->runtime.editor.reveal = false;
    node->runtime.editor.scroll_y = 25;
    SnapshotNode item;
    scene.PrepareTextVisual(*node, item);
    const auto &cells = node->runtime.text_cells;
    assert(cells.size() == 4);
    assert(cells.front().first == 4 && cells.front().second.y == -5);
    assert(cells.back().first == 7 && cells.back().second.y == 5);
    const auto *storage = cells.data();
    scene.PrepareTextVisual(*node, item);
    assert(cells.data() == storage);
    node->runtime.editor.scroll_y = 26;
    scene.PrepareTextVisual(*node, item);
    assert(cells.data() == storage && cells.front().second.y == -6);
}

struct ShapeCounter {
    std::size_t calls{};
    bool fail{};
    double scale{1};
};

struct CountingShaper {
    std::shared_ptr<ShapeCounter> counter;

    ShapedText operator()(std::string_view text, double size) const
    {
        ++counter->calls;
        if (counter->fail) {
            throw std::runtime_error("injected shaping failure");
        }
        ShapedText result{{}, text.size() * size * counter->scale / 2, size};
        if (!text.empty()) {
            result.glyphs.push_back({static_cast<unsigned char>(text.front()), {0, size / 2}});
        }
        return result;
    }
};

void CheckTextPreparationCache()
{
    auto blueprint = Root();
    blueprint.children.front().children.push_back(Box());
    auto &field = blueprint.children.front().children.front();
    field.kind = Kind::TextArea;
    field.properties = {{DslProperty::Text, std::string("aba\né\tc")},
                        {DslProperty::Action, std::string("edit")},
                        {DslProperty::Font, 10.0},
                        {DslProperty::Padding, 0.0}};
    auto counter = std::make_shared<ShapeCounter>();
    Scene scene(blueprint, CountingShaper{counter});
    const auto id = scene.Children(*scene.Find(scene.RegionId("retained"))).front()->id;
    auto *node = scene.EditNode(id);
    node->layout.bounds = {0, 0, 120, 60};
    SnapshotNode item;
    scene.PrepareTextVisual(*node, item);
    auto cached = node->runtime.text_preparation;
    auto calls = counter->calls;
    assert(calls > 0 && cached && cached->cells.size() == 8);
    assert(cached->cells[5].offset == 6); // UTF-8 byte offset after é.
    const auto glyphs = item.shaped;
    scene.PrepareTextVisual(*node, item);
    assert(counter->calls == calls && item.shaped == glyphs);
    node->runtime.editor.Select(0);
    node->runtime.editor.Select(2, true);
    node->layout.bounds.width = 60;
    node->EditContent().style.padding = 3;
    scene.PrepareTextVisual(*node, item);
    assert(counter->calls == calls && node->runtime.text_preparation == cached);
    assert(!item.text_selection.empty());

    const RegionUpdate update{"slot", Box("payload")};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    auto &candidate = *prepared->candidate_;
    assert(candidate.Find(id)->runtime.text_preparation == cached);
    {
        const PreparedRegionTransaction::ShapingScope scope(*prepared, scene);
        const auto local = candidate.PrepareTextLayout(*candidate.Find(id));
        assert(local != cached && local->scene != cached->scene);
        assert(candidate.PrepareTextLayout(*candidate.Find(id)) == local);
        assert(!candidate.node_owners_[id.index]); // Derived memo does not promote the view.
    }
    assert(node->runtime.text_preparation == cached);

    auto other_counter = std::make_shared<ShapeCounter>();
    other_counter->scale = 2;
    Scene other(blueprint, CountingShaper{other_counter});
    auto *other_node =
        other.EditNode(other.Children(*other.Find(other.RegionId("retained"))).front()->id);
    other_node->runtime.text_preparation = cached;
    const auto foreign = other.PrepareTextLayout(*other_node);
    assert(other_counter->calls > 0 && foreign != cached);
    assert(foreign->cells.front().bounds.width == cached->cells.front().bounds.width * 2);

    node->EditContent().style.font_size = 12;
    counter->fail = true;
    const auto cells = node->runtime.text_cells;
    bool failed = false;
    try {
        scene.PrepareTextVisual(*node, item);
    } catch (const std::runtime_error &) {
        failed = true;
    }
    assert(failed && node->runtime.text_preparation == cached && node->runtime.text_cells == cells);
    counter->fail = false;
    scene.PrepareTextVisual(*node, item);
    assert(node->runtime.text_preparation != cached);
    cached = node->runtime.text_preparation;
    node->EditContent().style.line_height = 30;
    assert(scene.PrepareTextLayout(*node) != cached);
    cached = node->runtime.text_preparation;
    node->runtime.editor.Assign("changed");
    assert(scene.PrepareTextLayout(*node) != cached);
    cached = node->runtime.text_preparation;
    node->EditContent().kind = Kind::TextField;
    assert(scene.PrepareTextLayout(*node) != cached);
    cached = node->runtime.text_preparation;
    scene.font_ = {42};
    assert(scene.PrepareTextLayout(*node) != cached);
}

void CheckResumableRegionValidation()
{
    Scene scene(Root(), Shape);
    const RegionUpdate update{"slot", Box("payload", 8)};
    auto prepared = scene.PrepareRegions(std::span(&update, 1), {}, true);
    const auto forever = std::chrono::steady_clock::time_point::max();
    using Phase = PreparedRegionTransaction::ValidationPhase;
    // Construction no longer runs the validation tail on its final node.
    while (prepared->ConstructedNodes() < 12) {
        assert(!scene.AdvanceRegions(*prepared, 1, forever));
    }
    assert(!prepared->Ready() && prepared->validation_phase_ == Phase::Global);
    assert(!prism::tests::CommitRegionsForTest(scene, *prepared, {}));
    bool rejected = false;
    try {
        (void)prepared->RegionId("payload");
    } catch (const std::logic_error &) {
        rejected = true;
    }
    assert(rejected);
    std::size_t global_steps = 0;
    while (prepared->validation_phase_ == Phase::Global) {
        assert(!scene.AdvanceRegions(*prepared, 1, std::chrono::steady_clock::now()));
        assert(!scene.AdvanceRegions(*prepared, 1, forever));
        assert(prepared->ConstructedNodes() == 12);
        assert(++global_steps < 200);
    }
    assert(global_steps > 12);
    assert(prepared->validation_phase_ == Phase::Scroll);
    std::size_t calls = 0;
    while (!prepared->Ready()) {
        const auto phase = prepared->validation_phase_;
        const auto cursor = prepared->validation_cursor_;
        const auto count = prepared->ConstructedNodes();
        assert(!scene.AdvanceRegions(*prepared, 1, std::chrono::steady_clock::now()));
        assert(prepared->validation_phase_ == phase && prepared->validation_cursor_ == cursor);
        scene.AdvanceRegions(*prepared, 1, forever);
        assert(prepared->ConstructedNodes() == count);
        if (prepared->validation_phase_ == phase && !prepared->Ready()) {
            assert(prepared->validation_cursor_ == cursor + 1);
        }
        assert(++calls < 100);
    }
    assert(calls == 6 * 13); // Six node passes, each with its own phase boundary.
    assert(prism::tests::CommitRegionsForTest(scene, *prepared, {}));
    CheckStorage(scene);
}

Blueprint FloatingValidationTree()
{
    auto root = Root();
    auto trigger = Box();
    trigger.properties.push_back({DslProperty::Action, std::string("menu")});
    root.children.push_back(trigger);
    trigger.properties.back().value = std::string("tip");
    root.children.push_back(trigger);
    trigger.properties.back().value = std::string("popup");
    root.children.push_back(trigger);

    auto menu = Box();
    menu.kind = Kind::Menu;
    menu.properties.push_back({DslProperty::PopupFor, std::string("menu")});
    auto item = Box();
    item.kind = Kind::MenuItem;
    item.properties.push_back({DslProperty::Action, std::string("sub")});
    menu.children.push_back(item);
    auto first_back = Box();
    first_back.kind = Kind::MenuBack;
    menu.children.push_back(first_back);
    root.children.push_back(menu);
    menu.properties.back().value = std::string("sub");
    menu.children.clear();
    auto back = Box();
    back.kind = Kind::MenuBack;
    menu.children.push_back(back);
    root.children.push_back(menu);

    auto popup = Box();
    popup.kind = Kind::Popup;
    popup.properties.push_back({DslProperty::PopupFor, std::string("popup")});
    root.children.push_back(popup);
    auto tip = Box();
    tip.kind = Kind::Tooltip;
    tip.properties.push_back({DslProperty::TooltipFor, std::string("tip")});
    Blueprint text;
    text.kind = Kind::Text;
    text.properties.push_back({DslProperty::Text, std::string(100, 'a')});
    tip.children = {text, text};
    root.children.push_back(tip);
    return root;
}

void CheckGlobalValidationBudgets()
{
    Scene scene(FloatingValidationTree(), Shape);
    const RegionUpdate update{"slot", Box("payload", 16)};
    auto prepared = scene.PrepareRegions(std::span(&update, 1), {}, true);
    const auto forever = std::chrono::steady_clock::time_point::max();
    using Phase = Scene::GlobalValidation::Phase;
    std::set<Phase> visited;
    std::size_t steps{};
    while (!prepared->Ready()) {
        if (prepared->global_validation_) {
            const auto &state = *prepared->global_validation_;
            visited.insert(state.phase);
            const auto phase = state.phase;
            const auto cursor = state.cursor;
            const auto path_size = state.graph_path.size();
            assert(!scene.AdvanceRegions(*prepared, 1, std::chrono::steady_clock::now()));
            assert(state.phase == phase && state.cursor == cursor &&
                   state.graph_path.size() == path_size);
        }
        scene.AdvanceRegions(*prepared, 1, forever);
        assert(++steps < 2000);
    }
    assert(visited.size() == 8);
    assert(prism::tests::CommitRegionsForTest(scene, *prepared, {}));
    CheckStorage(scene);

    auto cancelled = scene.PrepareRegions(std::span(&update, 1), {}, true);
    while (!cancelled->global_validation_ ||
           cancelled->global_validation_->phase != Phase::MenuGraph ||
           cancelled->global_validation_->graph_path.empty()) {
        assert(!scene.AdvanceRegions(*cancelled, 1, forever));
    }
    std::weak_ptr<const NodeDescriptor> discarded =
        cancelled->candidate_->Find(cancelled->candidate_->RegionId("payload"))
            ->Content()
            .descriptor;
    cancelled.reset();
    assert(discarded.expired());
    CheckStorage(scene);
}

void CheckGlobalValidationFailures()
{
    // Mutate the unpublished test candidate before indexing, so both synchronous
    // and budgeted validators see identical malformed content without UI policy
    // setters rejecting the fixture before validation is reached.
    for (unsigned failure = 0; failure < 6; ++failure) {
        Scene scene(FloatingValidationTree(), Shape);
        const RegionUpdate update{"slot", Box("payload")};
        auto prepared = scene.PrepareRegions(std::span(&update, 1), {}, true);
        const auto forever = std::chrono::steady_clock::time_point::max();
        while (prepared->ConstructedNodes() < scene.node_count_ - 3 + 1) {
            assert(!scene.AdvanceRegions(*prepared, 1, forever));
        }
        auto &candidate = *prepared->candidate_;
        for (const auto *node : candidate.nodes_) {
            if (!node) {
                continue;
            }
            const auto &content = node->Content();
            if (failure == 0 && content.action == "tip") {
                candidate.EditNode(node->id)->EditContent().action = "menu";
            } else if (failure == 1 && content.kind == Kind::MenuBack) {
                candidate.EditNode(node->id)->EditContent().kind = Kind::Box;
            } else if (failure == 2 && content.kind == Kind::Menu) {
                candidate.EditNode(node->id)->EditContent().popup_for = "sub";
            } else if (failure == 3 && content.kind == Kind::Text) {
                candidate.EditNode(node->id)->EditContent().text = std::string(200, 'a');
            } else if (failure == 4 && content.kind == Kind::Text) {
                candidate.EditNode(node->id)->EditContent().action = "forbidden";
            } else if (failure == 5 && content.kind == Kind::Tooltip) {
                candidate.EditNode(node->id)->EditContent().tooltip_for = "missing";
            }
        }
        bool sync_failed = false;
        try {
            candidate.PrepareInteractionTree();
        } catch (const std::invalid_argument &) {
            sync_failed = true;
        }
        assert(sync_failed);
        bool staged_failed = false;
        try {
            tests::FinishRegionPreparation(scene, *prepared);
        } catch (const std::invalid_argument &) {
            staged_failed = true;
        }
        assert(staged_failed && prepared->State() == RegionPreparationState::Failed);
        assert(!prism::tests::CommitRegionsForTest(scene, *prepared, {}) &&
               !scene.RegionId("payload"));
    }
}

void CheckValidationFailureAndCancellation()
{
    Scene scene(Root(), Shape);
    auto content = Box("payload");
    Blueprint progress;
    progress.kind = Kind::Progress;
    content.children.push_back(std::move(progress));
    const RegionUpdate update{"slot", std::move(content)};
    auto prepared = scene.PrepareRegions(std::span(&update, 1), {}, true);
    const auto forever = std::chrono::steady_clock::time_point::max();
    using Phase = PreparedRegionTransaction::ValidationPhase;
    while (prepared->validation_phase_ != Phase::Slider) {
        assert(!scene.AdvanceRegions(*prepared, 1, forever));
    }
    const auto payload = prepared->candidate_->RegionId("payload");
    const auto child =
        prepared->candidate_->Children(*prepared->candidate_->Find(payload)).front()->id;
    prepared->candidate_->EditNode(child)->EditContent().value = 2;
    bool failed = false;
    try {
        tests::FinishRegionPreparation(scene, *prepared);
    } catch (const std::invalid_argument &) {
        failed = true;
    }
    assert(failed && prepared->State() == RegionPreparationState::Failed);
    assert(!prism::tests::CommitRegionsForTest(scene, *prepared, {}) && !scene.RegionId("payload"));
    std::weak_ptr<const NodeDescriptor> discarded =
        prepared->candidate_->Find(child)->Content().descriptor;
    prepared.reset();
    assert(discarded.expired());
    auto cancelled = scene.PrepareRegions(std::span(&update, 1), {}, true);
    while (cancelled->validation_phase_ != Phase::Binding) {
        assert(!scene.AdvanceRegions(*cancelled, 1, forever));
    }
    discarded = cancelled->candidate_->Find(cancelled->candidate_->RegionId("payload"))
                    ->Content()
                    .descriptor;
    cancelled.reset();
    assert(discarded.expired());
    CheckStorage(scene);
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
        assert(prism::tests::CommitRegionsForTest(scene, *winner, {}));
        CheckStorage(scene);
        assert(scene.Find(retained) == retained_address);
        assert(scene.Find(next) == next_address);
        assert(scene.RetirementPending());
        while (scene.RetirementPending()) {
            assert(scene.AdvanceRetirement(1, std::chrono::steady_clock::time_point::max()) == 1);
        }
        assert(removed.expired());
        for (const auto id : old_topology.Children()) {
            assert(!scene.Find(id));
        }
        assert(!prism::tests::CommitRegionsForTest(scene, *loser, {}));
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
    assert(!view.node_owners_[id.index]);
    for (const auto *part : view.Children(*view.Find(id))) {
        assert(!view.node_owners_[part->id.index]);
        assert(part->state_owner == id && part->decorative);
    }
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
    assert(prism::tests::CommitRegionsForTest(scene, *prepared, {}));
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
    assert(prism::tests::PrepareLayoutForTest(*first, scene, {}));
    assert(&first->candidate_->Find(retained)->Content() == base);
    assert(first->SetBinding(scene, "width", 120.0));
    assert(&first->candidate_->Find(retained)->Content() != base);
    assert(first->candidate_->Find(retained)->Content().style.width == 120);
    assert(base->style.width == 100);
    assert(&second->candidate_->Find(retained)->Content() == base);
    first.reset();
    assert(&scene.Find(retained)->Content() == base);
    assert(prism::tests::PrepareLayoutForTest(*second, scene, {}));
    assert(prism::tests::CommitRegionsForTest(scene, *second, {}));
    // Layout projection, validation Build and publication must not write an
    // unchanged retained record just to copy the same values back into it.
    assert(&scene.Find(retained)->Content() == base);

    auto stale = tests::PrepareReadyForTest(scene, std::span(&update, 1), {}, true);
    assert(scene.SetProperty(retained, DslProperty::Width, 140.0));
    assert(&scene.Find(retained)->Content() != base);
    assert(stale->candidate_->Find(retained)->Content().style.width == 100);
    assert(!prism::tests::CommitRegionsForTest(scene, *stale, {}));
    stale.reset();
    assert(scene.Find(retained)->Content().style.width == 140);
}

void CheckContentLifetime()
{
    std::unique_ptr<Scene::NodeRecords> retained;
    contracts::NodeId id;
    {
        Scene scene(Root(), Shape);
        id = scene.RegionId("retained");
        retained = scene.node_records_->Fork();
    }
    assert(retained->Find(id)->region == "retained");
    assert(retained->Find(id)->style.width == 100);
    auto other = retained->Fork();
    other->Edit(id).style.width = 200;
    assert(retained->Find(id)->style.width == 100);
    retained->Reserve(id);
    other->Reserve(id);
    retained->SwapPrepared(id, *other, id);
    assert(retained->Find(id)->style.width == 200);
    assert(other->Find(id)->style.width == 100);
}

struct RecordProbe {
    static inline int copies{};
    static inline bool fail_copy{};
    int value{};
    RecordProbe() = default;

    RecordProbe(const RecordProbe &other) : value(other.value)
    {
        if (fail_copy) {
            throw std::runtime_error("record copy failure");
        }
        ++copies;
    }
};

void CheckRecordTableIsolation()
{
    using Records = NodeRecordTable<RecordProbe>;
    Records live;
    const contracts::NodeId first{0, 1};
    {
        Records isolated;
        isolated.Create(first);
        isolated.Edit(first).value = 1;
        isolated.Seal();
        RecordProbe::copies = 0;
        isolated.Edit(first).value = 2;
        assert(RecordProbe::copies == 0);
    }
    const contracts::NodeId neighbour{Records::PageSize - 1, 1};
    const contracts::NodeId next_page{Records::PageSize, 1};
    for (const auto id : {first, neighbour, next_page}) {
        live.Create(id);
        live.Edit(id).value = 10;
    }
    const auto *untouched = live.Find(neighbour);
    const auto *distant = live.Find(next_page);
    RecordProbe::copies = 0;
    auto candidate = live.Fork();
    auto cancelled = live.Fork();
    assert(RecordProbe::copies == 0);
    candidate->Edit(first).value = 20;
    assert(RecordProbe::copies == 1);
    assert(live.Find(first)->value == 10 && cancelled->Find(first)->value == 10);
    assert(candidate->Find(neighbour) == untouched && candidate->Find(next_page) == distant);
    candidate->Edit(first).value = 21;
    assert(RecordProbe::copies == 1);

    auto frozen = candidate->Fork();
    candidate->Edit(first).value = 22;
    assert(frozen->Find(first)->value == 21);
    live.Edit(first).value = 30;
    assert(cancelled->Find(first)->value == 10);
    cancelled.reset();

    RecordProbe::fail_copy = true;
    bool failed = false;
    try {
        candidate->Edit(next_page).value = 99;
    } catch (const std::runtime_error &) {
        failed = true;
    }
    RecordProbe::fail_copy = false;
    assert(failed && candidate->Find(next_page) == distant && distant->value == 10);

    const contracts::NodeId reused{first.index, 2};
    candidate->Create(reused);
    candidate->Edit(reused).value = 40;
    assert(!candidate->Find(first) && frozen->Find(first)->value == 21);
    live.Reserve(first);
    candidate->Reserve(reused);
    const auto copies = RecordProbe::copies;
    live.SwapPrepared(first, *candidate, reused);
    assert(live.Find(first)->value == 40 && candidate->Find(reused)->value == 30);
    assert(RecordProbe::copies == copies);
    live.PublishPrepared(reused, *candidate, reused);
    live.RemovePrepared(first); // must not erase the newly published generation
    live.Seal();
    assert(!live.Find(first) && live.Find(reused)->value == 30);
    live.Reserve(reused);
    live.RemovePrepared(reused);
    live.Seal();
    assert(!live.Find(reused) && candidate->Find(reused)->value == 30);
    assert(live.Find(neighbour) == untouched && live.Find(next_page) == distant);

    bool rejected = false;
    try {
        live.Create({Records::MaxSlots, 1});
    } catch (const std::length_error &) {
        rejected = true;
    }
    assert(rejected && live.Find(neighbour) == untouched);
}

void CheckBudgetedInputSnapshot()
{
    Scene scene(Root(), Shape);
    scene.SetViewport({400, 300});
    (void)scene.Build({1});
    const auto old = scene.InputGeometry();
    scene.input_snapshot_dirty_ = true;
    Scene::InputSnapshotWork unchanged(scene);
    const auto forever = std::chrono::steady_clock::time_point::max();
    assert(!unchanged.Advance(0, forever));
    while (!unchanged.Advance(1, forever)) {
        assert(scene.InputGeometry() == old);
    }
    assert(scene.InputGeometry() == old);
    scene.EditNode(scene.RootId())->layout.bounds.width += 1;
    scene.input_snapshot_dirty_ = true;
    {
        Scene::InputSnapshotWork cancelled(scene);
        assert(!cancelled.Advance(1, forever));
    }
    assert(scene.InputGeometry() == old && scene.input_snapshot_dirty_);
    Scene::InputSnapshotWork changed(scene);
    while (!changed.Advance(1, forever)) {
        assert(scene.InputGeometry() == old);
    }
    assert(scene.InputGeometry() != old);
    assert(scene.InputGeometry()->version > old->version);
}

void CheckWideInputProjection()
{
    auto blueprint = Root();
    blueprint.children.front().children.resize(512);
    Scene scene(std::move(blueprint), Shape);
    scene.SetViewport({400, 300});
    (void)scene.Build({1});
    const auto old = scene.InputGeometry();
    const auto forever = std::chrono::steady_clock::time_point::max();
    scene.input_snapshot_dirty_ = true;
    Scene::InputSnapshotWork work(scene);
    while (!work.Advance(1, forever)) {
        assert(scene.InputGeometry() == old);
    }
    assert(scene.InputGeometry() == old && work.completed > 512);
    Scene::RootInputSnapshotWork projected(scene, true);
    while (!projected.Advance(1, forever)) {
        assert(scene.InputGeometry() == old);
    }
    assert(projected.completed > 512);
    assert(scene.InputGeometry() != old && scene.InputGeometry()->nodes == old->nodes);
    assert(scene.InputGeometry()->version > old->version);
}

void CheckInputPublicationFailure()
{
    Scene scene(Root(), Shape);
    scene.SetViewport({400, 300});
    (void)scene.Build({1});
    const auto old = scene.InputGeometry();
    const auto version = scene.input_snapshot_version_;
    const auto forever = std::chrono::steady_clock::time_point::max();
    scene.EditNode(scene.RootId())->layout.bounds.width += 1;
    scene.input_snapshot_dirty_ = true;
    {
        Scene::InputSnapshotWork cancelled(scene);
        while (cancelled.phase != Scene::InputSnapshotWork::Phase::Root) {
            assert(!cancelled.Advance(1, forever));
            assert(scene.InputGeometry() == old && scene.input_snapshot_version_ == version);
        }
    }
    assert(scene.InputGeometry() == old && scene.input_snapshot_version_ == version);
    scene.input_snapshot_version_ = std::numeric_limits<std::uint64_t>::max();
    Scene::InputSnapshotWork exhausted(scene);
    bool failed = false;
    try {
        exhausted.Advance(100000, forever);
    } catch (const std::overflow_error &) {
        failed = true;
    }
    assert(failed && scene.InputGeometry() == old && scene.input_snapshot_dirty_);
    scene.input_snapshot_version_ = version;
    failed = false;
    try {
        exhausted.Advance(1, forever);
    } catch (const std::logic_error &) {
        failed = true;
    }
    assert(failed);

    Scene::RootInputSnapshotWork root(scene, true);
    assert(!root.Advance(0, forever));
    assert(!root.Advance(1, std::chrono::steady_clock::now()));
    assert(root.completed == 0 && scene.InputGeometry() == old);
    assert(!root.Advance(1, forever));
    scene.UpdateRootSurfaceInputSnapshot(true);
    const auto latest = scene.InputGeometry();
    failed = false;
    try {
        root.Advance(1, forever);
    } catch (const std::logic_error &) {
        failed = true;
    }
    assert(failed && scene.InputGeometry() == latest && latest != old);
    failed = false;
    try {
        root.Advance(1, forever);
    } catch (const std::logic_error &) {
        failed = true;
    }
    assert(failed);
}

void CheckBudgetedSceneBuild()
{
    Scene synchronous(Root(), Shape);
    Scene staged(Root(), Shape);
    synchronous.SetViewport({400, 300});
    staged.SetViewport({400, 300});
    const auto expected = synchronous.Build({1});
    staged.BeginBuild({1});
    const auto forever = std::chrono::steady_clock::time_point::max();
    std::size_t turns{};
    std::set<Scene::BuildPreparation::Phase> phases;
    while (!staged.BuildReady()) {
        phases.insert(staged.build_preparation_->phase);
        assert(staged.AdvanceBuild(0, forever) == 0);
        assert(staged.AdvanceBuild(1, std::chrono::steady_clock::now()) == 0);
        assert(staged.AdvanceBuild(1, forever) == 1);
        assert(++turns < 100000);
    }
    assert(phases.size() >= 15);
    const auto result = staged.TakeBuild();
    assert(expected && result &&
           contracts::SamePaintCommands(expected->commands, result->commands));
    assert(!staged.Build({1}));
    CheckStorage(staged);
    // Cancelling a private candidate during Build leaves the live scene untouched.
    const RegionUpdate update{"slot", Box("pending", 8)};
    const auto revision = staged.TransactionRevision();
    auto candidate = tests::PrepareReadyForTest(staged, std::span(&update, 1), {}, true);
    candidate->BeginValidation(staged, {});
    assert(!candidate->AdvanceValidation(staged, 20, forever));
    candidate.reset();
    assert(staged.TransactionRevision() == revision && !staged.RegionId("pending"));
    CheckStorage(staged);
}

void CheckBudgetedRetirement()
{
    Scene scene(Root(), Shape);
    scene.SetViewport({400, 300});
    (void)scene.Build({1});
    const RegionUpdate first{"slot", Box("first", 32)};
    auto prepared = tests::PrepareReadyForTest(scene, std::span(&first, 1), {}, true);
    assert(tests::CommitRegionsForTest(scene, *prepared, {}));
    assert(prepared->Consumed() && !prepared->candidate_ && scene.RetirementPending());
    const auto identity = scene.TransactionRevision();
    const auto visible = scene.RegionId("first");
    const auto *address = scene.Find(visible);
    const auto owners = scene.retired_region_->node_owners_.size();
    const auto forever = std::chrono::steady_clock::time_point::max();
    assert(owners > 1);
    assert(scene.AdvanceRetirement(0, forever) == 0);
    assert(scene.AdvanceRetirement(1, std::chrono::steady_clock::now()) == 0);
    assert(scene.retired_region_->node_owners_.size() == owners);
    assert(scene.AdvanceRetirement(1, forever) == 1);
    assert(scene.retired_region_->node_owners_.size() == owners - 1);
    assert(scene.Find(visible) == address && scene.TransactionRevision() == identity);
    CheckStorage(scene);

    // A second transaction drains the single retired batch through its own
    // budget before it can publish. No retirement queue can accumulate.
    const RegionUpdate second{"slot", Box("second", 4)};
    auto next = tests::PrepareReadyForTest(scene, std::span(&second, 1), {}, true);
    next->BeginValidation(scene, {});
    const auto before = next->CompletedWork();
    assert(!next->AdvanceValidation(scene, 1, forever));
    assert(next->CompletedWork() == before + 1);
    assert(scene.Find(visible) == address && !scene.RegionId("second"));
    assert(!scene.CommitRegions(*next, {}));
    std::size_t turns{};
    while (!next->AdvanceValidation(scene, 1, forever)) {
        assert(scene.Find(visible) == address);
        assert(++turns < 100000);
    }
    assert(!scene.RetirementPending());
    assert(scene.CommitRegions(*next, {}) && scene.RetirementPending());
    const auto latest = scene.RegionId("second");
    while (scene.RetirementPending()) {
        assert(scene.AdvanceRetirement(1, forever) == 1);
        assert(scene.RegionId("second") == latest);
        CheckStorage(scene);
    }
    assert(scene.AdvanceRetirement(1, forever) == 0);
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
    CheckBudgetedInputSnapshot();
    CheckInputPublicationFailure();
    CheckWideInputProjection();
    std::cerr << "CheckBudgetedSceneBuild\n";
    CheckBudgetedSceneBuild();
    std::cerr << "CheckBudgetedRetirement\n";
    CheckBudgetedRetirement();
    std::cerr << "CheckTopologySnapshots\n";
    CheckTopologySnapshots();
    std::cerr << "CheckReadOnlySliderValidation\n";
    CheckReadOnlySliderValidation();
    std::cerr << "CheckViewResolution\n";
    CheckViewResolution();
    std::cerr << "CheckContentIsolation\n";
    CheckContentIsolation();
    std::cerr << "CheckContentLifetime\n";
    CheckContentLifetime();
    std::cerr << "CheckRecordTableIsolation\n";
    CheckRecordTableIsolation();
    std::cerr << "CheckDemandDrivenNodes\n";
    CheckDemandDrivenNodes();
    std::cerr << "CheckResumableRegionValidation\n";
    CheckResumableRegionValidation();
    std::cerr << "CheckGlobalValidationBudgets\n";
    CheckGlobalValidationBudgets();
    std::cerr << "CheckGlobalValidationFailures\n";
    CheckGlobalValidationFailures();
    std::cerr << "CheckValidationFailureAndCancellation\n";
    CheckValidationFailureAndCancellation();
    std::cerr << "CheckLayoutWritebackIsolation\n";
    CheckLayoutWritebackIsolation();
    std::cerr << "CheckResolvedCandidateKeepsUnchangedNodes\n";
    CheckResolvedCandidateKeepsUnchangedNodes();
    std::cerr << "CheckBudgetedCandidateLayout\n";
    CheckBudgetedCandidateLayout();
    std::cerr << "CheckExplicitPublicationValidation\n";
    CheckExplicitPublicationValidation();
    std::cerr << "CheckTextGeometryWriteback\n";
    CheckTextGeometryWriteback();
    std::cerr << "CheckClippedTextGeometry\n";
    CheckClippedTextGeometry();
    std::cerr << "CheckTextPreparationCache\n";
    CheckTextPreparationCache();
    std::cerr << "CheckReadOnlyPublicationPlan\n";
    CheckReadOnlyPublicationPlan();
    std::cerr << "CheckPublicationRefreshesPromotedViews\n";
    CheckPublicationRefreshesPromotedViews();
    std::cerr << "CheckBindingPromotionDuringCommit\n";
    CheckBindingPromotionDuringCommit();
    std::cerr << "CheckIndependentLifetime\n";
    CheckIndependentLifetime();
    std::cerr << "CheckPublicationAndCancellation\n";
    CheckPublicationAndCancellation();
    std::cerr << "CheckFailedPartialPreparation\n";
    CheckFailedPartialPreparation();
}
