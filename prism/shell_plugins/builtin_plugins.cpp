#include "builtin_plugins.hpp"

#include "plugins/ai_presence_plugin.hpp"
#include "plugins/clock_plugin.hpp"
#include "plugins/control_center_plugin.hpp"
#include "plugins/input_dnd_plugin.hpp"
#include "plugins/network_plugin.hpp"
#include "plugins/power_plugin.hpp"
#include "plugins/system_health_plugin.hpp"
#include "plugins/volume_plugin.hpp"

#include <utility>

namespace prism::shell_plugins {

std::vector<std::unique_ptr<IShellPlugin>> CreateBuiltinPlugins()
{
    std::vector<std::unique_ptr<IShellPlugin>> plugins;
    plugins.reserve(8U);

    plugins.push_back(std::make_unique<ClockPlugin>());
    plugins.push_back(std::make_unique<AiPresencePlugin>());
    plugins.push_back(std::make_unique<SystemHealthPlugin>());

    auto volume = std::make_unique<VolumePlugin>();
    auto network = std::make_unique<NetworkPlugin>();
    auto input_dnd = std::make_unique<InputDndPlugin>();
    auto control_center = std::make_unique<ControlCenterPlugin>(*volume, *network, *input_dnd);
    auto power = std::make_unique<PowerPlugin>();

    plugins.push_back(std::move(volume));
    plugins.push_back(std::move(network));
    plugins.push_back(std::move(input_dnd));
    plugins.push_back(std::move(control_center));
    plugins.push_back(std::move(power));

    return plugins;
}

} // namespace prism::shell_plugins
