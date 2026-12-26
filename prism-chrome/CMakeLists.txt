prism_add_lumen_app(
    TARGET prism_chrome_module
    APP_ID prism_chrome
    MODULE_NAME chrome
    ENTRY_PRISM ui/chrome.prism
    DECORATION_PRISM ui/window_header.prism
    UI_FILES
        ui/presets.prism
    CONTRACT_NAMESPACE prism::chrome
    CONTRACT_HEADER chrome_contract.hpp
    LIBS
        prism_layout_templates
    SOURCES
        src/module.cpp
        src/chrome_module.cpp
)
