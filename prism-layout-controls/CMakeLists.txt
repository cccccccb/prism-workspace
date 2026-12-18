prism_add_lumen_app(
    TARGET prism_layout_controls_module
    APP_ID prism_layout_controls
    MODULE_NAME layout_controls
    ENTRY_PRISM ui/handle.prism
    CONTRACT_NAMESPACE prism::layout_controls
    CONTRACT_HEADER layout_controls_contract.hpp
    SOURCES src/module.cpp
)
