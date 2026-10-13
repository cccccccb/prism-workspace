#include "prism/wm/compositor.hpp"
#include "prism/wm/render_policy.hpp"
#include "prism/wm/wlr_server.hpp"
#include "prism/wm/wm_options.hpp"

#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unistd.h>

extern "C" {
#include <wlr/types/wlr_scene.h>
}

namespace {
using prism::wm::ParseWmOptions;
using prism::wm::ScanoutPolicy;
using prism::wm::WlrServer;
using prism::wm::WlrServerConfig;

std::optional<prism::wm::WmOptions> Parse(std::initializer_list<std::string_view> arguments)
{
    return ParseWmOptions(std::span(arguments.begin(), arguments.size()));
}

void VerifyPolicyNames()
{
    assert(WlrServerConfig{}.scanout == ScanoutPolicy::Auto);
    assert(prism::wm::ParseScanoutPolicy("auto") == ScanoutPolicy::Auto);
    assert(prism::wm::ParseScanoutPolicy("compose") == ScanoutPolicy::Compose);
    assert(prism::wm::ScanoutPolicyName(ScanoutPolicy::Auto) == "auto");
    assert(prism::wm::ScanoutPolicyName(ScanoutPolicy::Compose) == "compose");

    for (const auto value :
         {"", "Auto", "COMPOSE", "composited", "automatic", " auto", "compose ", "disable", "1"}) {
        assert(!prism::wm::ParseScanoutPolicy(value));
    }
    const std::string embedded_null("auto\0compose", 12);
    assert(!prism::wm::ParseScanoutPolicy(embedded_null));
}

void VerifyValidOptions()
{
    const auto defaults = Parse({});
    assert(defaults);
    assert(defaults->control_fd == -1 && defaults->parent_pid == 0);
    assert(defaults->rendering.scanout == ScanoutPolicy::Auto);

    const auto automatic = Parse({"--scanout", "auto"});
    assert(automatic && automatic->rendering.scanout == ScanoutPolicy::Auto);
    assert(automatic->control_fd == -1 && automatic->parent_pid == 0);

    const auto compose = Parse({"--parent-pid", "42", "--scanout", "compose", "--control-fd", "3"});
    assert(compose && compose->rendering.scanout == ScanoutPolicy::Compose);
    assert(compose->control_fd == 3 && compose->parent_pid == 42);

    const auto reordered = Parse({"--control-fd", "3", "--parent-pid", "42", "--scanout", "auto"});
    assert(reordered && reordered->rendering.scanout == ScanoutPolicy::Auto);
    assert(reordered->control_fd == 3 && reordered->parent_pid == 42);

    const std::string maximum = std::to_string(std::numeric_limits<int>::max());
    for (const auto option : {"--control-fd", "--parent-pid"}) {
        const auto minimum = Parse({option, "1"});
        const auto boundary = Parse({option, maximum});
        assert(minimum && boundary);
        if (std::string_view(option) == "--control-fd") {
            assert(minimum->control_fd == 1 &&
                   boundary->control_fd == std::numeric_limits<int>::max());
            assert(minimum->parent_pid == 0 && boundary->parent_pid == 0);
        } else {
            assert(minimum->parent_pid == 1 &&
                   boundary->parent_pid == std::numeric_limits<int>::max());
            assert(minimum->control_fd == -1 && boundary->control_fd == -1);
        }
    }
}

void VerifyRejectedOptions()
{
    for (const auto option : {"--scanout", "--control-fd", "--parent-pid"}) {
        assert(!Parse({option}));
        assert(!Parse({"--scanout", "auto", option}));
        assert(!Parse({option, ""}));
        assert(!Parse({option, "--scanout"}));
    }

    for (const auto value : {"Auto", "automatic", "composited", "0", "compose ", " auto"}) {
        assert(!Parse({"--scanout", value}));
    }
    assert(!Parse({"--scanout=compose"}));
    assert(!Parse({"--scanout=compose", "auto"}));
    assert(!Parse({"--unknown", "auto"}));
    assert(!Parse({"prism-wm", "--scanout", "compose"}));

    for (const auto option : {"--control-fd", "--parent-pid"}) {
        for (const auto value : {"0", "-1", "+1", " 1", "1 ", "1x", "1.0", "0x10",
                                 "999999999999999999999999999999999999"}) {
            assert(!Parse({option, value}));
        }
        const std::string overflow =
            std::to_string(static_cast<unsigned long long>(std::numeric_limits<int>::max()) + 1);
        assert(!Parse({option, overflow}));
        assert(!Parse({option, "3", option, "3"}));
        assert(!Parse({option, "3", "--scanout", "compose", option, "4"}));
    }

    assert(!Parse({"--scanout", "compose", "--scanout", "compose"}));
    assert(!Parse({"--scanout", "auto", "--control-fd", "3", "--scanout", "compose"}));
    const std::string embedded_null("3\0suffix", 8);
    assert(!Parse({"--control-fd", embedded_null}));
    assert(!Parse({"--parent-pid", embedded_null}));
}

class ScopedEnvironment {
public:
    explicit ScopedEnvironment(const char *name) : name_(name)
    {
        if (const char *value = std::getenv(name)) {
            original_ = value;
        }
    }

    ~ScopedEnvironment()
    {
        Set(original_);
    }

    ScopedEnvironment(const ScopedEnvironment &) = delete;
    ScopedEnvironment &operator=(const ScopedEnvironment &) = delete;

    void Set(const std::optional<std::string> &value) const
    {
        if (value) {
            assert(setenv(name_.c_str(), value->c_str(), 1) == 0);
        } else {
            assert(unsetenv(name_.c_str()) == 0);
        }
    }

    void Check(const std::optional<std::string> &expected) const
    {
        const char *actual = std::getenv(name_.c_str());
        assert(expected ? actual && *expected == actual : actual == nullptr);
    }

private:
    std::string name_;
    std::optional<std::string> original_;
};

class RuntimeDirectory {
public:
    RuntimeDirectory()
    {
        char pattern[] = "/tmp/prism-render-policy-XXXXXX";
        const char *directory = mkdtemp(pattern);
        assert(directory);
        path_ = directory;
    }

    ~RuntimeDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    const std::string &Path() const
    {
        return path_;
    }

private:
    std::string path_;
};

std::shared_ptr<prism::wm::Compositor> NewCompositor()
{
    auto compositor = std::make_shared<prism::wm::Compositor>();
    assert(compositor->Initialize());
    return compositor;
}

void CheckStopped(WlrServer &server)
{
    assert(!server.IsRunning());
    assert(!server.GetScene());
}

void VerifyNativePolicy(ScanoutPolicy policy, const ScopedEnvironment &legacy,
                        const ScopedEnvironment &visibility)
{
    WlrServer server(NewCompositor(), WlrServerConfig{policy});
    CheckStopped(server);

    const std::array<std::optional<std::string>, 3> values{std::string("0"), std::string("1"),
                                                           std::nullopt};
    for (const auto &value : values) {
        legacy.Set(value);
        visibility.Set(std::string("1"));

        const std::string socket = "wayland-policy-" + std::to_string(getpid());
        assert(server.Initialize(socket));
        assert(server.IsRunning() && server.GetScene());
        assert(server.GetScene()->direct_scanout == (policy == ScanoutPolicy::Auto));
        assert(!server.GetScene()->calculate_visibility);

        server.Start();
        server.RunEventLoopIteration(0);
        assert(server.GetScene()->direct_scanout == (policy == ScanoutPolicy::Auto));
        legacy.Check(value);
        visibility.Check(std::string("1"));

        server.Stop();
        CheckStopped(server);
        server.Stop();
        legacy.Check(value);
        visibility.Check(std::string("1"));
    }
}

void VerifyNativeDefault(const ScopedEnvironment &legacy, const ScopedEnvironment &visibility)
{
    legacy.Set(std::string("1"));
    visibility.Set(std::nullopt);
    WlrServer server(NewCompositor());
    assert(server.Initialize("wayland-policy-default-" + std::to_string(getpid())));
    assert(server.IsRunning() && server.GetScene());
    assert(server.GetScene()->direct_scanout);
    assert(server.GetScene()->calculate_visibility);
    legacy.Check(std::string("1"));
    visibility.Check(std::nullopt);

    server.Stop();
    CheckStopped(server);
    legacy.Check(std::string("1"));
    visibility.Check(std::nullopt);
}

void VerifyHeadless()
{
    RuntimeDirectory runtime;
    ScopedEnvironment runtime_environment("XDG_RUNTIME_DIR");
    ScopedEnvironment backends("WLR_BACKENDS");
    ScopedEnvironment renderer("WLR_RENDERER");
    ScopedEnvironment headless_outputs("WLR_HEADLESS_OUTPUTS");
    ScopedEnvironment modifiers("WLR_DRM_NO_MODIFIERS");
    ScopedEnvironment legacy("WLR_SCENE_DISABLE_DIRECT_SCANOUT");
    ScopedEnvironment visibility("WLR_SCENE_DISABLE_VISIBILITY");
    runtime_environment.Set(runtime.Path());
    backends.Set(std::string("headless"));
    renderer.Set(std::string("pixman"));
    headless_outputs.Set(std::string("1"));

    VerifyNativeDefault(legacy, visibility);
    VerifyNativePolicy(ScanoutPolicy::Compose, legacy, visibility);
    VerifyNativePolicy(ScanoutPolicy::Auto, legacy, visibility);

    WlrServer invalid(NewCompositor(), WlrServerConfig{static_cast<ScanoutPolicy>(255)});
    assert(!invalid.Initialize());
    CheckStopped(invalid);
}
} // namespace

int main(int argc, char **argv)
{
    if (argc != 2) {
        return 2;
    }
    const std::string_view mode(argv[1]);
    if (mode == "--options") {
        VerifyPolicyNames();
        VerifyValidOptions();
        VerifyRejectedOptions();
    } else if (mode == "--headless") {
        VerifyHeadless();
    } else {
        return 2;
    }
    std::puts("wm render policy: passed");
}
