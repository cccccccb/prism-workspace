if(PRISM_BUILD_COMPOSITOR AND TARGET prism_client_app)
    set(PORTAL_UI_DIR "${CMAKE_BINARY_DIR}/share/prism/portal")
    file(MAKE_DIRECTORY "${PORTAL_UI_DIR}")
    set(CHOOSER_PIR "${PORTAL_UI_DIR}/file_chooser.pir")
    set(CHOOSER_ENTRY "${CMAKE_CURRENT_SOURCE_DIR}/ui/file_chooser.prism")
    set(CHOOSER_PRESETS "${CMAKE_CURRENT_SOURCE_DIR}/ui/file_chooser_presets.prism")
    set(DIALOG_PIR "${PORTAL_UI_DIR}/dialog.pir")
    set(DIALOG_ENTRY "${CMAKE_CURRENT_SOURCE_DIR}/ui/dialog.prism")
    set(DIALOG_PRESETS "${CMAKE_CURRENT_SOURCE_DIR}/ui/dialog_presets.prism")
    set(NOTIFY_DESKTOP_PIR "${PORTAL_UI_DIR}/notify_desktop.pir")
    set(NOTIFY_DESKTOP_ENTRY "${CMAKE_CURRENT_SOURCE_DIR}/ui/notify_desktop.prism")
    set(NOTIFY_TOAST_PIR "${PORTAL_UI_DIR}/notify_toast.pir")
    set(NOTIFY_TOAST_ENTRY "${CMAKE_CURRENT_SOURCE_DIR}/ui/notify_toast.prism")
    set(NOTIFY_PRESETS "${CMAKE_CURRENT_SOURCE_DIR}/ui/notify_presets.prism")
    set(PORTAL_SIDEBAR_CFG "${CMAKE_SOURCE_DIR}/resources/portal/sidebar.json")

    prism_resolve_prismc(portal_prismc)
    if(portal_prismc)
        add_custom_command(
            OUTPUT "${CHOOSER_PIR}"
            COMMAND "${portal_prismc}" compile "${CHOOSER_ENTRY}" -o "${CHOOSER_PIR}"
            DEPENDS "${CHOOSER_ENTRY}" "${CHOOSER_PRESETS}" "${portal_prismc}"
            COMMENT "Compiling File Chooser Lumen UI for prism-portal"
            VERBATIM
        )
        add_custom_command(
            OUTPUT "${DIALOG_PIR}"
            COMMAND "${portal_prismc}" compile "${DIALOG_ENTRY}" -o "${DIALOG_PIR}"
            DEPENDS "${DIALOG_ENTRY}" "${DIALOG_PRESETS}" "${portal_prismc}"
            COMMENT "Compiling System Dialog Lumen UI for prism-portal"
            VERBATIM
        )
        add_custom_command(
            OUTPUT "${NOTIFY_DESKTOP_PIR}"
            COMMAND "${portal_prismc}" compile "${NOTIFY_DESKTOP_ENTRY}" -o "${NOTIFY_DESKTOP_PIR}"
            DEPENDS "${NOTIFY_DESKTOP_ENTRY}" "${NOTIFY_PRESETS}" "${portal_prismc}"
            COMMENT "Compiling Desktop Notification Lumen UI for prism-portal"
            VERBATIM
        )
        add_custom_command(
            OUTPUT "${NOTIFY_TOAST_PIR}"
            COMMAND "${portal_prismc}" compile "${NOTIFY_TOAST_ENTRY}" -o "${NOTIFY_TOAST_PIR}"
            DEPENDS "${NOTIFY_TOAST_ENTRY}" "${NOTIFY_PRESETS}" "${portal_prismc}"
            COMMENT "Compiling Window Toast Lumen UI for prism-portal"
            VERBATIM
        )
        add_custom_target(prism_portal_ui ALL
            DEPENDS "${CHOOSER_PIR}" "${DIALOG_PIR}" "${NOTIFY_DESKTOP_PIR}" "${NOTIFY_TOAST_PIR}"
        )
    else()
        message(FATAL_ERROR "prismc not found for prism-portal; set -DPRISM_HOST_PRISMC=<path>")
    endif()

    configure_file("${CHOOSER_ENTRY}" "${PORTAL_UI_DIR}/file_chooser.prism" COPYONLY)
    configure_file("${CHOOSER_PRESETS}" "${PORTAL_UI_DIR}/file_chooser_presets.prism" COPYONLY)
    configure_file("${DIALOG_ENTRY}" "${PORTAL_UI_DIR}/dialog.prism" COPYONLY)
    configure_file("${DIALOG_PRESETS}" "${PORTAL_UI_DIR}/dialog_presets.prism" COPYONLY)
    configure_file("${NOTIFY_DESKTOP_ENTRY}" "${PORTAL_UI_DIR}/notify_desktop.prism" COPYONLY)
    configure_file("${NOTIFY_TOAST_ENTRY}" "${PORTAL_UI_DIR}/notify_toast.prism" COPYONLY)
    configure_file("${NOTIFY_PRESETS}" "${PORTAL_UI_DIR}/notify_presets.prism" COPYONLY)
    configure_file("${PORTAL_SIDEBAR_CFG}" "${PORTAL_UI_DIR}/sidebar.json" COPYONLY)

    add_executable(prism-portal
        file_chooser_helpers.cpp
        sidebar_config.cpp
        sidebar_providers.cpp
        sidebar_mounts.cpp
        file_chooser_model.cpp
        file_chooser_window.cpp
        chooser_provider.cpp
        dialog_model.cpp
        dialog_window.cpp
        dialog_provider.cpp
        notify_model.cpp
        notify_windows.cpp
        notify_provider.cpp
        notify_shell_bridge.cpp
        portal_daemon.cpp
        main.cpp
    )
    add_dependencies(prism-portal prism_portal_ui)
    target_include_directories(prism-portal PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
    target_link_libraries(prism-portal
        PRIVATE
            prism_client_app
            prism_lumen_runtime
            prism_theme_compiler
            prism_svc
            nlohmann_json::nlohmann_json
    )
    target_compile_features(prism-portal PRIVATE cxx_std_20)
    set_target_properties(prism-portal PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    )

    install(FILES
        "${CHOOSER_PIR}" "${CHOOSER_ENTRY}" "${CHOOSER_PRESETS}"
        "${DIALOG_PIR}" "${DIALOG_ENTRY}" "${DIALOG_PRESETS}"
        "${NOTIFY_DESKTOP_PIR}" "${NOTIFY_DESKTOP_ENTRY}"
        "${NOTIFY_TOAST_PIR}" "${NOTIFY_TOAST_ENTRY}" "${NOTIFY_PRESETS}"
        "${PORTAL_SIDEBAR_CFG}"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/prism/portal"
    )
endif()
