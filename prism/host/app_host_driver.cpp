#include "app_host_p.hpp"
#include "prism/platform/egl_driver.hpp"

namespace prism::sdk {

bool AppHost::PrepareDriver()
{
    auto &self = *impl_;
    if (self.failed || self.bound_once || self.closed || !self.frontend ||
        !self.frontend->FrontendReady()) {
        return false;
    }
    if (self.driver_preparation_attempted) {
        return self.driver_preparation_ready;
    }

    self.driver_preparation_attempted = true;
    self.startup.driver_preparation_attempted = true;
    host_detail::DurationTimer driver_timer(self.startup.driver_prepare_us);
    self.driver_preparation_ready = platform::PrepareEglDriver();
    self.startup.driver_preparation_ready = self.driver_preparation_ready;

    return self.driver_preparation_ready;
}

} // namespace prism::sdk
