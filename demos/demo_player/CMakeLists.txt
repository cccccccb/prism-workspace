prism_add_lumen_app(
    TARGET prism_music_module
    APP_ID demo_player
    MODULE_NAME player
    ENTRY_PRISM app.prism
    PREVIEW_PRISM preview.prism
    CONTRACT_NAMESPACE prism::player
    CONTRACT_HEADER player_contract.hpp
    SOURCES
        module.cpp
        player.cpp
        catalogue.cpp
    LIBS
        nlohmann_json::nlohmann_json
    UI_FILES
        ui/presets.prism
    ASSETS
        assets/catalog.json
        assets/README.md
        assets/cover_1.png
        assets/cover_2.png
        assets/cover_3.png
        assets/vinyl_disc.png
)
