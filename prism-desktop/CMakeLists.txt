prism_add_lumen_app(
    TARGET prism_desktop_module
    APP_ID prism_desktop
    MODULE_NAME desktop
    ENTRY_PRISM ui/desktop.prism
    CONTRACT_NAMESPACE prism::desktop
    CONTRACT_HEADER desktop_contract.hpp
    SOURCES
        src/desktop_module.cpp
        src/desktop_presets.cpp
        src/desktop_wallpaper.cpp
        src/overview_model.cpp
        src/snap_assist_model.cpp
        src/module.cpp
)

target_link_libraries(prism_desktop_module PRIVATE
    nlohmann_json::nlohmann_json
)

find_program(PRISM_THUMBNAILER gdk-pixbuf-thumbnailer)

set(PRISM_DESKTOP_WP_OUT "${CMAKE_BINARY_DIR}/share/prism/apps/prism_desktop/assets/wallpapers")
set(PRISM_DESKTOP_WP_THUMBS "${PRISM_DESKTOP_WP_OUT}/thumbs")
file(MAKE_DIRECTORY "${PRISM_DESKTOP_WP_OUT}" "${PRISM_DESKTOP_WP_THUMBS}")

file(GLOB PRISM_BUILTIN_WALLPAPERS
    "${CMAKE_SOURCE_DIR}/resources/wallpapers/*.png"
    "${CMAKE_SOURCE_DIR}/resources/wallpapers/*.jpg"
    "${CMAKE_SOURCE_DIR}/resources/wallpapers/*.jpeg"
)

set(PRISM_WP_OUTPUTS "")
foreach(_wp ${PRISM_BUILTIN_WALLPAPERS})
    get_filename_component(_wp_stem "${_wp}" NAME_WE)
    get_filename_component(_wp_ext "${_wp}" EXT)
    string(TOLOWER "${_wp_ext}" _wp_ext_lower)

    set(_full_png "${PRISM_DESKTOP_WP_OUT}/${_wp_stem}.png")
    set(_thumb_png "${PRISM_DESKTOP_WP_THUMBS}/${_wp_stem}.png")

    if(_wp_ext_lower STREQUAL ".png")
        add_custom_command(
            OUTPUT "${_full_png}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_wp}" "${_full_png}"
            DEPENDS "${_wp}"
            COMMENT "Staging wallpaper ${_wp_stem}.png"
        )
        list(APPEND PRISM_WP_OUTPUTS "${_full_png}")
    elseif(PRISM_THUMBNAILER)
        add_custom_command(
            OUTPUT "${_full_png}"
            COMMAND "${PRISM_THUMBNAILER}" -s 1920 "${_wp}" "${_full_png}"
            DEPENDS "${_wp}"
            COMMENT "Converting wallpaper ${_wp_stem} to PNG"
        )
        list(APPEND PRISM_WP_OUTPUTS "${_full_png}")
    endif()

    if(PRISM_THUMBNAILER AND (_wp_ext_lower STREQUAL ".png" OR PRISM_THUMBNAILER))
        add_custom_command(
            OUTPUT "${_thumb_png}"
            COMMAND "${PRISM_THUMBNAILER}" -s 240 "${_wp}" "${_thumb_png}"
            DEPENDS "${_wp}"
            COMMENT "Generating wallpaper thumbnail ${_wp_stem}.png"
        )
        list(APPEND PRISM_WP_OUTPUTS "${_thumb_png}")
    endif()
endforeach()

add_custom_target(prism_desktop_wallpapers ALL DEPENDS ${PRISM_WP_OUTPUTS})
add_dependencies(prism_desktop_module prism_desktop_wallpapers)

install(DIRECTORY "${PRISM_DESKTOP_WP_OUT}/"
    DESTINATION "share/prism/apps/prism_desktop/assets/wallpapers")
