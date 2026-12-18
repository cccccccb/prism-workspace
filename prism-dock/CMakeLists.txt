prism_add_lumen_app(
    TARGET prism_dock_module
    APP_ID prism_dock
    MODULE_NAME dock
    ENTRY_PRISM ui/dock.prism
    CONTRACT_NAMESPACE prism::dock
    CONTRACT_HEADER dock_contract.hpp
    SOURCES src/module.cpp
)
