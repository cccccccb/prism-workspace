#include "prism/contracts/display_list_validation.hpp"
#include "prism/contracts/paint_content.hpp"
#include <cassert>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace prism::contracts;

template <typename Error = std::invalid_argument, typename Callable> void Rejects(Callable call)
{
    bool rejected = false;
    try {
        call();
    } catch (const Error &) {
        rejected = true;
    }
    assert(rejected);
}

DrawCommand Fill(std::uint8_t red = 20)
{
    return FillRect{{1, 2, 30, 40}, {red, 30, 40, 255}};
}

DisplayList Frame(std::vector<DrawCommand> commands)
{
    return {{1}, 1, std::move(commands)};
}

std::shared_ptr<PaintContent> Manual(std::uint64_t value, std::vector<DrawCommand> commands)
{
    auto content = std::make_shared<PaintContent>();
    content->id = {999, value};
    content->revision = 1;
    content->commands = std::move(commands);
    return content;
}

void IdentityAndLifetime()
{
    PaintContentPool producer;
    PaintContentPool independent;
    const auto id = producer.Reserve();
    const auto other_id = independent.Reserve();
    assert(id.producer != other_id.producer && id.value == other_id.value && id.value != 0);

    const auto first = producer.Publish(id, {Fill()});
    const auto same = producer.Publish(id, {Fill()});
    assert(first == same && first->revision == 1 && first->id == id);
    const auto changed = producer.Publish(id, {Fill(21)});
    assert(changed != first && changed->id == first->id && changed->revision == 2);
    assert(std::get<FillRect>(first->commands[0]).color.r == 20);
    assert(std::get<FillRect>(changed->commands[0]).color.r == 21);

    const auto ink = producer.Publish(id, {Fill(21)}, LogicalRect{1, 2, 30, 40});
    assert(ink->revision == 3 && ink->local_ink == (LogicalRect{1, 2, 30, 40}));
    assert(producer.Publish(id, {Fill(21)}, LogicalRect{1, 2, 30, 40}) == ink);

    auto old_frame = Frame({PaintInstance{ink, {}}});
    auto next_frame = old_frame;
    next_frame.generation = 200;
    assert(SamePaintCommands(old_frame.commands, next_frame.commands));
    const auto independent_value = independent.Publish(other_id, {Fill(21)});
    assert(SamePaintCommands(old_frame.commands,
                             Frame({PaintInstance{independent_value, {}}}).commands));
    assert(!(PaintInstance{ink, {}} == PaintInstance{independent_value, {}}));

    producer.Retire(id);
    Rejects([&] { producer.Publish(id, {Fill()}); });
    Rejects([&] { producer.Retire(id); });
    const auto replacement = producer.Reserve();
    assert(replacement.producer == id.producer && replacement.value > id.value);
    ValidateDisplayList(old_frame);
    assert(PaintCommandView(old_frame).Commands().size() == 1);
}

void ChildRevisionAndOrder()
{
    PaintContentPool pool;
    const auto child_id = pool.Reserve();
    const auto sibling_id = pool.Reserve();
    const auto parent_id = pool.Reserve();
    const auto child = pool.Publish(child_id, {Fill(10)});
    const auto sibling = pool.Publish(sibling_id, {Fill(20)});
    const auto parent =
        pool.Publish(parent_id, {PaintInstance{child, {}}, PaintInstance{sibling, {}}});
    assert(pool.Publish(parent_id, {PaintInstance{child, {}}, PaintInstance{sibling, {}}}) ==
           parent);

    const auto next_child = pool.Publish(child_id, {Fill(11)});
    const auto next_parent =
        pool.Publish(parent_id, {PaintInstance{next_child, {}}, PaintInstance{sibling, {}}});
    assert(next_parent->revision == parent->revision + 1);
    assert(std::get<PaintInstance>(parent->commands[0]).content == child);
    assert(pool.Publish(parent_id, next_parent->commands) == next_parent);
    assert(!SamePaintCommands(parent->commands, next_parent->commands));

    const auto ordered =
        pool.Publish(parent_id, {PaintInstance{sibling, {}}, PaintInstance{next_child, {}}});
    assert(ordered->revision == next_parent->revision + 1);
    assert(!SamePaintCommands(ordered->commands, next_parent->commands));
    const auto scoped = pool.Publish(
        parent_id, {PaintInstance{sibling, {PushOpacity{0.5}}}, PaintInstance{next_child, {}}});
    assert(scoped->revision == ordered->revision + 1);
    const auto scope_reordered =
        pool.Publish(parent_id, {PaintInstance{sibling, {PushTransform{}, PushOpacity{0.5}}},
                                 PaintInstance{next_child, {}}});
    assert(scope_reordered->revision == scoped->revision + 1);
    assert(pool.Publish(parent_id, scope_reordered->commands) == scope_reordered);
}

void ScopeOrderAndLeafReferences()
{
    PaintContentPool pool;
    DrawGlyphRun glyphs;
    glyphs.font = {7};
    glyphs.glyphs.assign(1000, {42, {4, 16}});
    const auto leaf = pool.Publish(pool.Reserve(), {std::move(glyphs)});
    const PaintInstance instance{
        leaf,
        {PushTransform{{1, 0, 3, 0, 1, 4}}, PushOpacity{0.5}, PushClipRect{{0, 0, 100, 100}}}};
    auto frame = Frame({Fill(), instance, Fill(30), instance});
    ValidateDisplayList(frame);
    const PaintCommandView view(frame);
    const auto commands = view.Commands();
    assert(commands.size() == 16 && commands[0] == &frame.commands[0]);
    assert(std::holds_alternative<PushTransform>(*commands[1]));
    assert(std::holds_alternative<PushOpacity>(*commands[2]));
    assert(std::holds_alternative<PushClipRect>(*commands[3]));
    assert(commands[4] == &leaf->commands[0] && commands[12] == &leaf->commands[0]);
    assert(std::get<DrawGlyphRun>(*commands[4]).glyphs.data() ==
           std::get<DrawGlyphRun>(leaf->commands[0]).glyphs.data());
    assert(std::holds_alternative<PopClip>(*commands[5]));
    assert(std::holds_alternative<PopOpacity>(*commands[6]));
    assert(std::holds_alternative<PopTransform>(*commands[7]));
    assert(commands[8] == &frame.commands[2]);

    const std::vector<DrawCommand> expected{Fill(),
                                            PushTransform{{1, 0, 3, 0, 1, 4}},
                                            PushOpacity{0.5},
                                            PushClipRect{{0, 0, 100, 100}},
                                            leaf->commands[0],
                                            PopClip{},
                                            PopOpacity{},
                                            PopTransform{},
                                            Fill(30),
                                            PushTransform{{1, 0, 3, 0, 1, 4}},
                                            PushOpacity{0.5},
                                            PushClipRect{{0, 0, 100, 100}},
                                            leaf->commands[0],
                                            PopClip{},
                                            PopOpacity{},
                                            PopTransform{}};
    assert(SamePaintCommands(frame.commands, expected));

    PaintCommandView moved(frame);
    const auto *push = moved.Commands()[1];
    PaintCommandView destination(std::move(moved));
    assert(destination.Commands()[1] == push && moved.Commands().empty());
}

void ResourceClosure()
{
    PaintContentPool pool;
    const auto image_child =
        pool.Publish(pool.Reserve(), {DrawImage{{9}, {0, 0, 20, 20}, ImageFit::Fill},
                                      DrawImage{{3}, {0, 0, 10, 10}, ImageFit::Cover}});
    const auto font_child =
        pool.Publish(pool.Reserve(), {DrawGlyphRun{{8}, {{40, {2, 12}}}, {1, 2, 3, 255}, 14},
                                      DrawGlyphRun{{2}, {}, {1, 2, 3, 255}, 16}});
    const auto root =
        pool.Publish(pool.Reserve(), {PaintInstance{image_child, {}}, PaintInstance{font_child, {}},
                                      PaintInstance{image_child, {PushOpacity{0}}}});
    assert(root->images == (std::vector<ResourceId>{{3}, {9}}));
    assert(root->fonts == (std::vector<ResourceId>{{2}, {8}}));
    const auto frame = Frame({PaintInstance{root, {}}});
    pool.Retire(image_child->id);
    pool.Retire(font_child->id);
    pool.Retire(root->id);
    ValidateDisplayList(frame);
    assert(PaintCommandView(frame).Commands().size() == 8);
}

void CheckRange(const PaintInstanceRange &range, const PaintInstance *instance, std::size_t begin,
                std::size_t content_begin, std::size_t content_end, std::size_t end)
{
    assert(range.instance == instance && range.begin == begin &&
           range.content_begin == content_begin && range.content_end == content_end &&
           range.end == end);
}

void InstanceRanges()
{
    PaintContentPool pool;
    const auto leaf =
        pool.Publish(pool.Reserve(), {DrawGlyphRun{{7}, {{42, {4, 16}}}, {20, 30, 40, 255}, 14}});
    const auto empty = pool.Publish(pool.Reserve(), {});
    const auto branch = pool.Publish(
        pool.Reserve(),
        {Fill(10), PaintInstance{leaf, {PushTransform{{1, 0, 3, 0, 1, 4}}, PushOpacity{0.5}}},
         PaintInstance{empty, {}}, Fill(11)});
    const auto frame =
        Frame({Fill(9), PaintInstance{branch, {PushClipRect{{0, 0, 100, 100}}, PushOpacity{0.75}}},
               PaintInstance{branch, {}}});
    PaintCommandView view(frame);
    const auto ranges = view.Instances();
    const auto commands = view.Commands();
    assert(commands.size() == 19 && ranges.size() == 6);

    const auto *first = std::get_if<PaintInstance>(&frame.commands[1]);
    const auto *second = std::get_if<PaintInstance>(&frame.commands[2]);
    const auto *nested = std::get_if<PaintInstance>(&branch->commands[1]);
    const auto *blank = std::get_if<PaintInstance>(&branch->commands[2]);
    CheckRange(ranges[0], first, 1, 3, 10, 12);
    CheckRange(ranges[1], nested, 4, 6, 7, 9);
    CheckRange(ranges[2], blank, 9, 9, 9, 9);
    CheckRange(ranges[3], second, 12, 12, 19, 19);
    CheckRange(ranges[4], nested, 13, 15, 16, 18);
    CheckRange(ranges[5], blank, 18, 18, 18, 18);
    assert(commands[6] == &leaf->commands[0] && commands[15] == commands[6]);
    assert(std::get<DrawGlyphRun>(*commands[6]).glyphs.data() ==
           std::get<DrawGlyphRun>(leaf->commands[0]).glyphs.data());
    assert(std::holds_alternative<PushClipRect>(*commands[ranges[0].begin]));
    assert(std::holds_alternative<PopClip>(*commands[ranges[0].end - 1]));
    assert(std::holds_alternative<PushTransform>(*commands[ranges[1].begin]));
    assert(std::holds_alternative<PopTransform>(*commands[ranges[1].end - 1]));

    PaintCommandView moved(std::move(view));
    assert(view.Instances().empty() && moved.Instances().data() == ranges.data());
    PaintCommandView assigned(frame);
    assigned = std::move(moved);
    assert(moved.Instances().empty() && assigned.Instances().data() == ranges.data());
    CheckRange(assigned.Instances()[4], nested, 13, 15, 16, 18);

    const auto flat = Frame({Fill()});
    assert(PaintCommandView(flat).Instances().empty());
    const auto blank_frame = Frame({PaintInstance{empty, {PushOpacity{0.5}}}});
    const PaintCommandView blank_view(blank_frame);
    assert(blank_view.Commands().size() == 2 && blank_view.Instances().size() == 1);
    CheckRange(blank_view.Instances()[0], std::get_if<PaintInstance>(&blank_frame.commands[0]), 0,
               1, 1, 2);
}

void InvalidGraphAndLocalScopes()
{
    Rejects([] { PaintCommandView(Frame({PaintInstance{}})); });
    auto bad = Manual(1, {Fill()});
    bad->id.producer = 0;
    Rejects([&] { PaintCommandView(Frame({PaintInstance{bad, {}}})); });
    bad->id.producer = 999;
    bad->id.value = 0;
    Rejects([&] { PaintCommandView(Frame({PaintInstance{bad, {}}})); });
    bad->id.value = 1;
    bad->revision = 0;
    Rejects([&] { PaintCommandView(Frame({PaintInstance{bad, {}}})); });

    auto a = Manual(10, {});
    auto b = Manual(11, {PaintInstance{a, {}}});
    a->commands = {PaintInstance{b, {}}};
    Rejects([&] { PaintCommandView(Frame({PaintInstance{a, {}}})); });
    a->commands.clear();
    b->commands.clear();

    const auto pop = Manual(12, {PopOpacity{}});
    Rejects([&] { PaintCommandView(Frame({PushOpacity{0.5}, PaintInstance{pop, {}}})); });
    const auto open = Manual(13, {PushClipRect{{0, 0, 10, 10}}});
    Rejects([&] { PaintCommandView(Frame({PaintInstance{open, {}}, PopClip{}})); });
    Rejects([] { PaintCommandView(Frame({PushOpacity{1}, PopTransform{}})); });
    Rejects([] { ValidateDisplayList(DisplayList{{}, 1, {Fill()}}); });
}

void IndependentDepthBudgets()
{
    std::shared_ptr<const PaintContent> content = Manual(1, {Fill()});
    for (std::uint64_t depth = 1; depth < 1024; ++depth) {
        content = Manual(depth + 1, {PaintInstance{content, {}}});
    }
    std::vector<DrawCommand> commands(256, PushOpacity{1});
    commands.emplace_back(PaintInstance{content, {}});
    commands.insert(commands.end(), 256, PopOpacity{});
    const auto frame = Frame(commands);
    ValidateDisplayList(frame);
    const PaintCommandView view(frame);
    assert(view.Commands().size() == 513 && view.Instances().size() == 1024);
    assert(view.Instances().front().begin == 256 && view.Instances().back().content_end == 257 &&
           view.Instances().front().end == 257);

    const auto too_deep = Manual(1025, {PaintInstance{content, {}}});
    Rejects([&] { PaintCommandView(Frame({PaintInstance{too_deep, {}}})); });
    commands.insert(commands.begin(), PushOpacity{1});
    commands.emplace_back(PopOpacity{});
    Rejects([&] { PaintCommandView(Frame(commands)); });

    const auto leaf = Manual(1026, {Fill()});
    std::vector<PaintScope> scopes(256, PushOpacity{1});
    ValidateDisplayList(Frame({PaintInstance{leaf, scopes}}));
    scopes.emplace_back(PushOpacity{1});
    Rejects([&] { PaintCommandView(Frame({PaintInstance{leaf, scopes}})); });
}

void ExpandedBudgets()
{
    const auto content = Manual(1, std::vector<DrawCommand>(1000, Fill()));
    const auto at_limit = Frame(std::vector<DrawCommand>(100, PaintInstance{content, {}}));
    ValidateDisplayList(at_limit);
    assert(PaintCommandView(at_limit).Commands().size() == 100000);
    Rejects([&] {
        PaintCommandView(Frame(std::vector<DrawCommand>(101, PaintInstance{content, {}})));
    });
    const auto max_leaf = Manual(2, std::vector<DrawCommand>(100000, Fill()));
    ValidateDisplayList(Frame({PaintInstance{max_leaf, {}}}));
    Rejects([&] { PaintCommandView(Frame({PaintInstance{max_leaf, {PushOpacity{1}}}})); });
    Rejects([] { PaintCommandView(Frame(std::vector<DrawCommand>(100001, Fill()))); });

    const auto empty = Manual(3, {});
    const auto pair = Manual(4, {PaintInstance{empty, {}}, PaintInstance{empty, {}}});
    Rejects(
        [&] { PaintCommandView(Frame(std::vector<DrawCommand>(50000, PaintInstance{pair, {}}))); });
}

void PublishedPreparation()
{
    PaintContentPool pool;
    const auto leaf = pool.Publish(pool.Reserve(), {Fill()});
    assert(leaf->PreparedView());
    const auto parent = pool.Publish(pool.Reserve(), {PaintInstance{leaf, {PushOpacity{0.5}}}});
    assert(parent->PreparedView()->InstanceDepth() == 1);
    assert(parent->PreparedView()->ScopeDepth() == 1);
    const auto list = Frame({PaintInstance{parent, {PushClipRect{{0, 0, 10, 10}}}}});
    ValidateDisplayList(list);
    assert(SamePaintCommands(list.commands, list.commands));
    auto copied = std::make_shared<PaintContent>(*parent);
    assert(!copied->PreparedView());
    copied->commands = {PopOpacity{}};
    Rejects([&] { ValidateDisplayList(Frame({PaintInstance{copied, {}}})); });
    auto invalid_scopes = Frame({PaintInstance{parent, {PushOpacity{2}}}});
    Rejects([&] { ValidateDisplayList(invalid_scopes); });

    const auto large = pool.Publish(pool.Reserve(), std::vector<DrawCommand>(1000, Fill()));
    ValidateDisplayList(Frame(std::vector<DrawCommand>(100, PaintInstance{large, {}})));
    Rejects([&] {
        ValidateDisplayList(Frame(std::vector<DrawCommand>(101, PaintInstance{large, {}})));
    });
    std::shared_ptr<const PaintContent> deep = leaf;
    for (int i = 0; i < 256; ++i) {
        deep = pool.Publish(pool.Reserve(), {PaintInstance{deep, {PushOpacity{1}}}});
    }
    ValidateDisplayList(Frame({PaintInstance{deep, {}}}));
    Rejects([&] { pool.Publish(pool.Reserve(), {PaintInstance{deep, {PushOpacity{1}}}}); });
}

void NumericAndNamespaceBounds()
{
    PaintContentPool pool;
    const auto id = pool.Reserve();
    const auto first = pool.Publish(id, {Fill()});
    Rejects([&] { pool.Publish({0, id.value}, {Fill()}); });
    Rejects([&] { pool.Publish({id.producer, 0}, {Fill()}); });
    Rejects([&] { pool.Publish({id.producer, UINT64_MAX}, {Fill()}); });
    Rejects([&] { pool.Publish({UINT64_MAX, id.value}, {Fill()}); });
    Rejects([&] { pool.Publish(id, {Fill()}, LogicalRect{0, 0, -1, 2}); });
    Rejects([&] { pool.Publish(id, {Fill()}, LogicalRect{0, 0, 1000001, 2}); });
    Rejects([&] {
        pool.Publish(id, {Fill()}, LogicalRect{0, std::numeric_limits<double>::infinity(), 1, 2});
    });
    Rejects([&] {
        pool.Publish(id,
                     {PushOpacity{std::numeric_limits<double>::quiet_NaN()}, Fill(), PopOpacity{}});
    });
    assert(pool.Publish(id, {Fill()}) == first);

    const auto leaf = Manual(1, {Fill()});
    Rejects([&] { ValidateDisplayList(Frame({PaintInstance{leaf, {PushOpacity{2}}}})); });
    PushTransform transform;
    transform.values[0] = std::numeric_limits<double>::quiet_NaN();
    Rejects([&] { ValidateDisplayList(Frame({PaintInstance{leaf, {transform}}})); });
    PushProjectiveTransform singular;
    singular.matrix.values = {};
    Rejects([&] { ValidateDisplayList(Frame({PaintInstance{leaf, {singular}}})); });
    const auto ink = pool.Publish(id, {Fill()}, LogicalRect{-1000000, 1000000, 1000000, 0});
    assert(ink->local_ink && ink->revision == 2);
}

void BudgetedPublication()
{
    PaintContentPool pool;
    const auto id = pool.Reserve();
    const auto old = pool.Publish(id, {Fill()});
    const auto forever = std::chrono::steady_clock::time_point::max();
    {
        PaintPublicationWork cancelled(pool, id, std::vector<DrawCommand>(100, Fill(90)));
        assert(!cancelled.Advance(8, forever));
    }
    assert(pool.Publish(id, {Fill()}) == old);
    PaintPublicationWork work(pool, id, std::vector<DrawCommand>(100, Fill(91)));
    std::size_t turns{};
    while (!work.Ready()) {
        const auto before = work.CompletedWork();
        assert(!work.Advance(0, forever));
        assert(!work.Advance(1, std::chrono::steady_clock::now()));
        assert(work.CompletedWork() == before);
        work.Advance(1, forever);
        assert(work.CompletedWork() == before + 1);
        assert(old->revision == 1 && old->commands.size() == 1);
        assert(++turns < 10000);
    }
    assert(work.Result()->revision == 2 && work.Result()->commands.size() == 100);
    assert(pool.Publish(id, work.Result()->commands) == work.Result());
    PaintPublicationWork stale(pool, id, {Fill(92)});
    const auto fresh = pool.Publish(id, {Fill(93)});
    Rejects<std::logic_error>([&] { stale.Advance(10000, forever); });
    assert(pool.Publish(id, {Fill(93)}) == fresh);
    PaintPublicationWork invalid(pool, id, {PopOpacity{}});
    Rejects([&] { invalid.Advance(10000, forever); });
    Rejects<std::logic_error>([&] { invalid.Advance(1, forever); });
    assert(pool.Publish(id, {Fill(93)}) == fresh);
}

void UntrustedResourceClosure()
{
    PaintContentPool pool;
    const auto trusted =
        pool.Publish(pool.Reserve(), {DrawImage{{3}, {0, 0, 5, 5}, ImageFit::Fill}});
    auto external = Manual(700, {DrawImage{{9}, {0, 0, 5, 5}, ImageFit::Fill}});
    external->images = {{999}}; // External summaries must never be trusted.
    auto copied = std::make_shared<PaintContent>(*trusted);
    copied->commands = {DrawImage{{7}, {0, 0, 5, 5}, ImageFit::Fill}};
    assert(!copied->PreparedView());
    PaintPublicationWork work(
        pool, pool.Reserve(),
        {PaintInstance{trusted, {}}, PaintInstance{external, {}}, PaintInstance{copied, {}}});
    const auto forever = std::chrono::steady_clock::time_point::max();
    while (!work.Ready()) {
        const auto before = work.CompletedWork();
        work.Advance(1, forever);
        assert(work.CompletedWork() == before + 1);
    }
    assert(work.Result()->images == (std::vector<ResourceId>{{3}, {7}, {9}}));
    assert(work.Result()->fonts.empty());
}

void BudgetedExpansion()
{
    PaintContentPool pool;
    const auto leaf = pool.Publish(pool.Reserve(), std::vector<DrawCommand>(1000, Fill()));
    const auto parent = pool.Publish(pool.Reserve(), {PaintInstance{leaf, {PushOpacity{0.5}}}});
    const auto raw = Manual(1, {PushClipRect{{0, 0, 20, 20}}, PaintInstance{parent, {}}, PopClip{},
                                PaintInstance{leaf, {}}});
    const auto frame =
        Frame({PaintInstance{raw, {PushOpacity{0.8}}}, PaintInstance{parent, {}}, Fill(99)});
    const PaintCommandView synchronous(frame);
    PaintExpansionWork work(frame.commands);
    const auto forever = std::chrono::steady_clock::time_point::max();
    Rejects<std::logic_error>([&] { (void)work.Take(); });
    std::size_t turns{};
    while (!work.Ready()) {
        const auto before = work.CompletedWork();
        assert(!work.Advance(0, forever));
        assert(!work.Advance(1, std::chrono::steady_clock::now()));
        assert(work.CompletedWork() == before);
        work.Advance(1, forever);
        assert(work.CompletedWork() == before + 1);
        assert(++turns < 4000);
    }
    // Already published children must also yield while copying their command
    // references and nested occurrence ranges, rather than hiding a bulk step.
    assert(turns > synchronous.Commands().size());
    assert(work.Advance(0, forever));
    auto result = work.Take();
    assert(!work.Ready());
    Rejects<std::logic_error>([&] { (void)work.Take(); });
    Rejects<std::logic_error>([&] { work.Advance(1, forever); });
    assert(result.Commands().size() == synchronous.Commands().size());
    assert(result.Instances().size() == synchronous.Instances().size());
    assert(result.InstanceDepth() == synchronous.InstanceDepth());
    assert(result.ScopeDepth() == synchronous.ScopeDepth());
    for (std::size_t i = 0; i < result.Commands().size(); ++i) {
        assert(*result.Commands()[i] == *synchronous.Commands()[i]);
    }
    for (std::size_t i = 0; i < result.Instances().size(); ++i) {
        const auto &expected = synchronous.Instances()[i];
        CheckRange(result.Instances()[i], expected.instance, expected.begin, expected.content_begin,
                   expected.content_end, expected.end);
    }
    ValidatePaintCommands(result);

    const auto invalid = Frame({Fill(), PushOpacity{1}, PopClip{}});
    PaintExpansionWork failed(invalid.commands);
    assert(!failed.Advance(2, forever));
    Rejects([&] { failed.Advance(1, forever); });
    assert(!failed.Ready());
    Rejects<std::logic_error>([&] { failed.Advance(1, forever); });
    Rejects<std::logic_error>([&] { (void)failed.Take(); });
    for (std::size_t budget : {1, 2, 3, 10, 100, 1001}) {
        PaintExpansionWork cancelled(frame.commands);
        assert(!cancelled.Advance(budget, forever));
    }
    PaintExpansionWork restarted(frame.commands);
    assert(restarted.Advance(10000, forever));
    assert(restarted.Take().Commands().size() == synchronous.Commands().size());

    const auto empty = Frame({});
    PaintExpansionWork blank(empty.commands);
    assert(blank.Advance(1, forever) && blank.Take().Commands().empty());
    auto cycle = Manual(2, {});
    cycle->commands = {PaintInstance{cycle, {}}};
    const auto cyclic = Frame({PaintInstance{cycle, {}}});
    PaintExpansionWork rejected(cyclic.commands);
    Rejects([&] { rejected.Advance(20, forever); });
    cycle->commands.clear();
}

void BudgetedValidation()
{
    DrawGlyphRun run;
    run.font_size = 16;
    run.glyphs.resize(100);
    auto frame = Frame({PushOpacity{0.5}, run, PopOpacity{}, Fill()});
    PaintCommandView view(frame);
    PaintValidationWork work(view);
    const auto forever = std::chrono::steady_clock::time_point::max();
    std::size_t turns{};
    while (!work.Ready()) {
        const auto before = work.CompletedWork();
        assert(!work.Advance(0, forever));
        assert(!work.Advance(1, std::chrono::steady_clock::now()));
        assert(work.CompletedWork() == before);
        work.Advance(1, forever);
        assert(work.CompletedWork() == before + 1);
        assert(++turns < 200);
    }
    assert(turns > run.glyphs.size());
    assert(work.Advance(0, forever));
    ValidateDisplayList(frame);

    run.glyphs.back().origin.x = std::numeric_limits<double>::quiet_NaN();
    auto invalid = Frame({run});
    PaintCommandView invalid_view(invalid);
    PaintValidationWork rejected(invalid_view);
    assert(!rejected.Advance(50, forever));
    Rejects([&] { rejected.Advance(200, forever); });
    assert(!rejected.Ready());
    Rejects<std::logic_error>([&] { rejected.Advance(1, forever); });
    Rejects([&] { ValidateDisplayList(invalid); });

    PaintContentPool pool;
    auto published = pool.Publish(pool.Reserve(), {Fill()});
    auto nested = Frame({PaintInstance{published, {PushOpacity{0.5}}}, run});
    PaintCommandView nested_view(nested);
    PaintValidationWork nested_work(nested_view);
    Rejects([&] { nested_work.Advance(1000, forever); });
    auto invalid_scope = Frame({PaintInstance{published, {PushOpacity{2}}}});
    PaintCommandView scope_view(invalid_scope);
    PaintValidationWork scope_work(scope_view);
    Rejects([&] { scope_work.Advance(1000, forever); });

    auto valid = Frame({PaintInstance{published, {PushOpacity{0.5}}}});
    PaintCommandView valid_view(valid);
    {
        PaintValidationWork cancelled(valid_view);
        assert(!cancelled.Advance(1, forever));
    }
    PaintValidationWork restarted(valid_view);
    assert(restarted.Advance(1000, forever));
}

} // namespace

int main()
{
    IdentityAndLifetime();
    ChildRevisionAndOrder();
    ScopeOrderAndLeafReferences();
    InstanceRanges();
    ResourceClosure();
    InvalidGraphAndLocalScopes();
    IndependentDepthBudgets();
    ExpandedBudgets();
    NumericAndNamespaceBounds();
    PublishedPreparation();
    BudgetedPublication();
    UntrustedResourceClosure();
    BudgetedExpansion();
    BudgetedValidation();
    std::cout << "paint_content_test: identity, lifetime, order, resources and bounds passed\n";
}
