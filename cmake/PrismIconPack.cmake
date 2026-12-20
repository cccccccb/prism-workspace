# Build-time SVG -> freedesktop / GTK4 4-channel symbolic PNG icon pack rules.

include(GNUInstallDirs)
find_program(PRISM_RSVG_CONVERT rsvg-convert REQUIRED)
find_program(PRISM_ICON_PYTHON python3 REQUIRED)

function(prism_add_icon_theme THEME_NAME SOURCE_DIR)
    set(out_dir "${CMAKE_BINARY_DIR}/share/prism/icons/${THEME_NAME}")
    set(stamp_file "${out_dir}/.packed.stamp")
    file(GLOB_RECURSE svg_sources CONFIGURE_DEPENDS
        "${SOURCE_DIR}/*.svg"
        "${SOURCE_DIR}/index.theme"
    )

    add_custom_command(
        OUTPUT "${stamp_file}"
        COMMAND "${PRISM_ICON_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/prism-icon-pack.py"
                --src "${SOURCE_DIR}"
                --out "${out_dir}"
                --rsvg-convert "${PRISM_RSVG_CONVERT}"
                --sizes "24,48"
                --stamp "${stamp_file}"
        DEPENDS ${svg_sources} "${CMAKE_SOURCE_DIR}/tools/prism-icon-pack.py"
        COMMENT "Preprocessing icon theme '${THEME_NAME}' via rsvg-convert"
        VERBATIM
    )
    add_custom_target(prism_icon_theme_${THEME_NAME} ALL DEPENDS "${stamp_file}")

    install(DIRECTORY "${out_dir}/"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/prism/icons/${THEME_NAME}"
        PATTERN ".packed.stamp" EXCLUDE
    )
endfunction()
