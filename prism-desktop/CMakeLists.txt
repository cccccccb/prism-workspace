prism_add_lumen_app(
    TARGET prism_desktop_module
    APP_ID prism_desktop
    MODULE_NAME desktop
    ENTRY_PRISM ui/desktop.prism
    CONTRACT_NAMESPACE prism::desktop
    CONTRACT_HEADER desktop_contract.hpp
    SOURCES src/module.cpp
)
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/share/prism/apps/prism_desktop/assets/wallpapers")
configure_file("${CMAKE_SOURCE_DIR}/resources/wallpapers/anime_girl.png"
    "${CMAKE_BINARY_DIR}/share/prism/apps/prism_desktop/assets/wallpapers/anime_girl.png" COPYONLY)
install(FILES "${CMAKE_SOURCE_DIR}/resources/wallpapers/anime_girl.png"
    DESTINATION "share/prism/apps/prism_desktop/assets/wallpapers")
