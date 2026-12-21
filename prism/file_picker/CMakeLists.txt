if(PRISM_BUILD_COMPOSITOR AND TARGET prism_client_app)
    set(PICKER_UI_DIR "${CMAKE_BINARY_DIR}/share/prism/file_picker")
    file(MAKE_DIRECTORY "${PICKER_UI_DIR}")
    set(PICKER_PIR "${PICKER_UI_DIR}/file_picker.pir")
    set(PICKER_ENTRY "${CMAKE_CURRENT_SOURCE_DIR}/ui/file_picker.prism")
    set(PICKER_PRESETS "${CMAKE_CURRENT_SOURCE_DIR}/ui/presets.prism")
    set(PICKER_SIDEBAR_CFG "${CMAKE_SOURCE_DIR}/resources/file_picker/sidebar.json")

    prism_resolve_prismc(picker_prismc)
    if(picker_prismc)
        add_custom_command(
            OUTPUT "${PICKER_PIR}"
            COMMAND "${picker_prismc}" compile "${PICKER_ENTRY}" -o "${PICKER_PIR}"
            DEPENDS "${PICKER_ENTRY}" "${PICKER_PRESETS}" "${picker_prismc}"
            COMMENT "Compiling Lumen UI for prism-file-picker"
            VERBATIM
        )
        add_custom_target(prism_file_picker_ui ALL DEPENDS "${PICKER_PIR}")
    else()
        message(FATAL_ERROR "prismc not found for prism-file-picker; set -DPRISM_HOST_PRISMC=<path>")
    endif()

    configure_file("${PICKER_ENTRY}" "${PICKER_UI_DIR}/file_picker.prism" COPYONLY)
    configure_file("${PICKER_PRESETS}" "${PICKER_UI_DIR}/presets.prism" COPYONLY)
    configure_file("${PICKER_SIDEBAR_CFG}" "${PICKER_UI_DIR}/sidebar.json" COPYONLY)

    add_executable(prism-file-picker
        picker_helpers.cpp
        sidebar_config.cpp
        sidebar_providers.cpp
        sidebar_mounts.cpp
        picker_model.cpp
        picker_window.cpp
        picker_daemon.cpp
        main.cpp
    )
    add_dependencies(prism-file-picker prism_file_picker_ui)
    target_include_directories(prism-file-picker PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
    target_link_libraries(prism-file-picker
        PRIVATE
            prism_client_app
            prism_lumen_runtime
            prism_theme_compiler
            prism_svc
            nlohmann_json::nlohmann_json
    )
    target_compile_features(prism-file-picker PRIVATE cxx_std_20)
    set_target_properties(prism-file-picker PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    )

    install(FILES "${PICKER_PIR}" "${PICKER_ENTRY}" "${PICKER_PRESETS}" "${PICKER_SIDEBAR_CFG}"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/prism/file_picker"
    )
endif()
