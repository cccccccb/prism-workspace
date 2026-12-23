prism_add_lumen_app(
    TARGET prism_topbar_module
    APP_ID prism_topbar
    MODULE_NAME topbar
    ENTRY_PRISM ui/topbar.prism
    UI_FILES
        ui/presets.prism
    ASSETS
        assets/prism_logo_idle.png
        assets/prism_logo_aurora.png
    CONTRACT_NAMESPACE prism::topbar
    CONTRACT_HEADER topbar_contract.hpp
    SOURCES
        src/module.cpp
        src/shell_host_model.cpp
        src/immersive_gesture.cpp
)
