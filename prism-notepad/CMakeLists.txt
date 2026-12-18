prism_add_lumen_app(
    TARGET prism_notepad_module
    APP_ID prism_notepad
    MODULE_NAME notepad
    ENTRY_PRISM app.prism
    PREVIEW_PRISM preview.prism
    CONTRACT_NAMESPACE prism::notepad
    CONTRACT_HEADER notepad_contract.hpp
    SOURCES
        module.cpp
        notepad.cpp
        notepad_tasks.cpp
        notepad_files.cpp
        notepad_publish.cpp
        notepad_feedback.cpp
        files.cpp
    LIBS
        prism_owner_task_contract
        prism_text_buffer
        nlohmann_json::nlohmann_json
    UI_FILES
        ui/presets.prism
        ui/toolbar.prism
        ui/editor.prism
        ui/status.prism
)
