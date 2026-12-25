prism_add_lumen_app(
    TARGET prism_dock_module
    APP_ID prism_dock
    MODULE_NAME dock
    ENTRY_PRISM ui/dock.prism
    CONTRACT_NAMESPACE prism::dock
    CONTRACT_HEADER dock_contract.hpp
    SOURCES
        src/dock_models.cpp
        src/dock_module.cpp
        src/dock_panel_host.cpp
        src/module.cpp
)

target_link_libraries(prism_dock_module PRIVATE
    nlohmann_json::nlohmann_json
)
