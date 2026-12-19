prism_add_lumen_app(
    TARGET prism_counter_starter_module
    APP_ID counter_starter
    MODULE_NAME counter_starter
    ENTRY_PRISM app.prism
    PREVIEW_PRISM preview.prism
    CONTRACT_NAMESPACE prism::counter_starter
    CONTRACT_HEADER counter_contract.hpp
    SOURCES
        module.cpp
        counter.cpp
    UI_FILES
        ui/presets.prism
)
