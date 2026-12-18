#include "desktop_contract.hpp"

#include "prism/app/module_adapter.hpp"

namespace prism::desktop {

class DesktopModule {
public:
    explicit DesktopModule(const PrismHostApiV1 *) noexcept
    {
    }
};

} // namespace prism::desktop

PRISM_REGISTER_MODULE(prism::desktop::DesktopModule, prism::desktop::Contract)
