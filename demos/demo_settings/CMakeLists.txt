file(GLOB SETTINGS_ASSET_FILES RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.png")

prism_add_lumen_app(
    TARGET prism_settings_module
    APP_ID demo_settings
    MODULE_NAME settings
    ENTRY_PRISM app.prism
    CONTRACT_NAMESPACE prism::settings
    CONTRACT_HEADER settings_contract.hpp
    SOURCES
        module.cpp
        metrics.cpp
    UI_FILES
        ui/presets.prism
    ASSETS
        ${SETTINGS_ASSET_FILES}
)
