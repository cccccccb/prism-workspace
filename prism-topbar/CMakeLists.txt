prism_add_lumen_app(
    TARGET prism_topbar_module
    APP_ID prism_topbar
    MODULE_NAME topbar
    ENTRY_PRISM ui/topbar.prism
    CONTRACT_NAMESPACE prism::topbar
    CONTRACT_HEADER topbar_contract.hpp
    SOURCES
        src/module.cpp
        src/topbar_gestures.cpp
        src/wm_bridge.cpp
        src/blueprint_model.cpp
        src/lens_model.cpp
)
