#include "fixtures/domain_author.hpp"
#include "fixtures/resource_root.hpp"

#include "prism/theme/compiler.hpp"
#include "prism/theme/motion_compiler.hpp"
#include <array>
#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include <unistd.h>
using namespace prism;

namespace {
contracts::MotionSet CompileFixture(std::string source)
{
    return theme::CompileMotion(tests::DomainDocument(std::move(source), {"Prism.Motion"}));
}

struct PackageExpectation {
    const char *id;
    std::uint32_t enter_ms;
    std::uint32_t exit_ms;
};

void CheckTaskTiming(const contracts::MotionSet &motion, const PackageExpectation &expected)
{
    const auto *enter = contracts::FindMotion(motion, "task.open");
    const auto *exit = contracts::FindMotion(motion, "task.close");
    assert(enter && exit);
    assert(enter->duration_ms == expected.enter_ms);
    assert(exit->duration_ms == expected.exit_ms);
    assert(enter->easing == contracts::MotionEasing::EaseOutCubic);
    assert(exit->easing == contracts::MotionEasing::EaseInCubic);
}

void Reject(const std::function<void()> &call)
{
    bool rejected{};
    try {
        call();
    } catch (const std::exception &) {
        rejected = true;
    }
    assert(rejected);
}

void CheckSource()
{
    const auto set = CompileFixture(R"(
        MotionSet("fixture") {
            Transition("panel.visibility", timing:"later")
            Timing("later", durationMs:120, easing:"easeOutCubic")
        })");
    assert(set.id == "fixture" && set.transitions.size() == 1);
    assert(contracts::FindMotion(set, "panel.visibility")->duration_ms == 120);
    assert(!contracts::FindMotion(set, "missing"));
    assert(!contracts::FindMotion(set, "task.open"));
    assert(!contracts::FindMotion(set, "task.close"));
    for (const auto *body :
         {"Timing(\"a\",durationMs:0.5,easing:\"linear\")",
          "Timing(\"a\",durationMs:10001,easing:\"linear\")",
          "Timing(\"a\",durationMs:1,easing:\"unknown\")",
          "Timing(\"a\",durationMs:1,easing:\"linear\",extra:1)",
          "Transition(\"x\",timing:\"absent\")",
          "Transition(\"x\",timing:\"base\") Transition(\"x\",timing:\"base\")", "Unknown()"}) {
        Reject([&] {
            CompileFixture(std::string("MotionSet(\"test\") {") +
                           "Timing(\"base\",durationMs:0,easing:\"linear\") " + body + "}");
        });
    }
    Reject([] { CompileFixture("MotionSet(\"x\"){}"); });
    Reject([] { CompileFixture(std::string(65537, ' ')); });
}

void CheckGeometrySource()
{
    const std::string source = R"(
MotionSet("fixture") {
    Timing("enter",durationMs:180,easing:"easeOutCubic")
    Transition("task.open",timing:"enter")
    TaskPresentation {
        PanelHidden(translateX:0,translateY:14,scale:0.98,originX:0.5,originY:1,opacity:0)
        OwnerOpen(translateX:0,translateY:-4,scale:0.98,originX:0.5,originY:0.5,opacity:0.92)
        PanelProjection(rotateX:0,distance:900)
    }
})";
    const auto set = CompileFixture(source);
    assert(set.task_geometry && set.task_geometry->panel_hidden.translate_y == 14);
    assert(set.task_geometry->owner_open.opacity == .92);
    const std::array mutations{
        std::pair{"MotionSet(\"fixture\")", "MotionSet(\"fixture\",version:2)"},
        std::pair{"translateY:14", "translateY:513"},
        std::pair{"translateY:-4", "translateY:-513"},
        std::pair{"scale:0.98", "scale:0"},
        std::pair{"originX:0.5", "originX:1.1"},
        std::pair{"opacity:0)", "opacity:0.1)"},
        std::pair{"opacity:0.92", "opacity:2"},
        std::pair{"translateX:0,", ""},
        std::pair{"translateX:0,", "translateX:0,translateX:1,"},
        std::pair{"OwnerOpen", "PanelHidden"},
        std::pair{"TaskPresentation {", "TaskPresentation(extra:1) {"},
    };
    for (const auto &[before, after] : mutations) {
        auto invalid = source;
        const auto position = invalid.find(before);
        assert(position != std::string::npos);
        invalid.replace(position, std::char_traits<char>::length(before), after);
        Reject([&] { CompileFixture(invalid); });
    }
}

void CheckTimingOnlyCapability(const std::string &source, contracts::ThemeSnapshot snapshot,
                               contracts::MotionSet motion)
{
    std::erase_if(motion.transitions, [](const contracts::MotionTransition &entry) {
        return entry.name == "task.open" || entry.name == "task.close";
    });
    motion.task_geometry.reset();
    contracts::ValidateMotion(motion);
    assert(theme::CompileTheme(source, 1, "dark", &motion).motion == motion);

    snapshot.motion = motion;
    const auto decoded = contracts::DecodeTheme(contracts::EncodeTheme(snapshot));
    assert(decoded == snapshot);
    assert(!contracts::FindMotion(decoded.motion, "task.open"));
    assert(!contracts::FindMotion(decoded.motion, "task.close"));
}

void CheckProjectionSource()
{
    const std::string source = R"(
MotionSet("fixture") {
    Timing("enter",durationMs:180,easing:"easeOutCubic")
    Transition("task.open",timing:"enter")
    TaskPresentation {
        PanelHidden(translateX:0,translateY:14,scale:0.98,originX:0.5,originY:1,opacity:0)
        OwnerOpen(translateX:0,translateY:-4,scale:0.98,originX:0.5,originY:0.5,opacity:0.92)
        PanelProjection(rotateX:16,distance:900)
    }
})";
    const auto motion = CompileFixture(source);
    assert(motion.task_geometry && motion.task_geometry->panel_projection);
    assert(motion.task_geometry->panel_projection->rotate_x_degrees == 16);
    assert(motion.task_geometry->panel_projection->distance == 900);
    const std::array mutations{
        std::pair{"MotionSet(\"fixture\")", "MotionSet(\"fixture\",version:3)"},
        std::pair{"rotateX:16", "rotateX:46"},
        std::pair{"rotateX:16", "rotateX:-46"},
        std::pair{"distance:900", "distance:255"},
        std::pair{"distance:900", "distance:8193"},
        std::pair{"rotateX:16,", ""},
        std::pair{"rotateX:16,", "rotateX:16,rotateX:1,"},
        std::pair{"PanelProjection(rotateX:16,distance:900)", ""},
        std::pair{
            "PanelProjection(rotateX:16,distance:900)",
            "PanelProjection(rotateX:16,distance:900) PanelProjection(rotateX:0,distance:900)"}};
    for (const auto &[before, after] : mutations) {
        auto invalid = source;
        const auto at = invalid.find(before);
        assert(at != std::string::npos);
        invalid.replace(at, std::char_traits<char>::length(before), after);
        Reject([&] { CompileFixture(invalid); });
    }
}

void CheckPackages()
{
    const auto root = tests::ResourceRoot();
    const std::array<PackageExpectation, 3> packages{
        {{"prism", 180, 140}, {"subtle", 120, 100}, {"instant", 0, 0}}};
    for (const auto &expected : packages) {
        const auto *id = expected.id;
        const auto motion = theme::LoadMotion(root / "motions", id);
        assert(contracts::FindMotion(motion, "group.geometry"));
        CheckTaskTiming(motion, expected);
        if (std::string_view(id) == "instant") {
            assert(!motion.task_geometry);
            for (const auto &entry : motion.transitions) {
                assert(entry.duration_ms == 0);
            }
        } else {
            assert(motion.task_geometry && motion.task_geometry->panel_projection);
            const auto &projection = *motion.task_geometry->panel_projection;
            assert(projection.rotate_x_degrees == (std::string_view(id) == "prism" ? 16 : 8));
            assert(projection.distance == (std::string_view(id) == "prism" ? 900 : 1200));
        }
        auto snapshot = theme::LoadTheme(root / "themes", "glass", 1);
        std::ifstream input(root / "themes/glass/theme.prism");
        std::string source((std::istreambuf_iterator<char>(input)), {});
        const std::string reference = "motion: \"prism\"";
        const auto position = source.find(reference);
        assert(position != std::string::npos);
        source.replace(position, reference.size(), "motion: \"" + std::string(id) + "\"");
        const auto compiled = theme::CompileTheme(source, 1, "dark", &motion);
        assert(compiled.motion == motion);
        Reject([&] { theme::CompileTheme(source, 1); });
        snapshot.motion = motion;
        const auto bytes = contracts::EncodeTheme(snapshot);
        const auto decoded = contracts::DecodeTheme(bytes);
        assert(decoded == snapshot);
        CheckTaskTiming(decoded.motion, expected);
        CheckTimingOnlyCapability(source, snapshot, motion);
        for (std::size_t i = bytes.size() - 10; i < bytes.size(); ++i) {
            Reject([&] { contracts::DecodeTheme(std::span(bytes).first(i)); });
        }
        auto invalid = snapshot;
        invalid.motion.transitions.push_back(invalid.motion.transitions.front());
        Reject([&] { contracts::EncodeTheme(invalid); });
        invalid = snapshot;
        invalid.schema_version = 2;
        Reject([&] { contracts::EncodeTheme(invalid); });
    }
    Reject([&] { theme::LoadMotion(root / "motions", "../prism"); });
    Reject([&] { theme::LoadMotion(root / "motions", "absent"); });

    auto directory =
        (std::filesystem::temp_directory_path() / "prism-motion-package.XXXXXX").string();
    assert(mkdtemp(directory.data()));
    const std::filesystem::path temp(directory);
    std::filesystem::create_directory_symlink(root / "motions/prism", temp / "escape");
    Reject([&] { theme::LoadMotion(temp, "escape"); });
    std::filesystem::create_directories(temp / "mismatch");
    std::filesystem::copy_file(root / "motions/prism/motion.prism", temp / "mismatch/motion.prism");
    Reject([&] { theme::LoadMotion(temp, "mismatch"); });
    std::filesystem::remove_all(temp);
}
} // namespace

int main()
{
    CheckSource();
    CheckGeometrySource();
    CheckProjectionSource();
    CheckPackages();
}
