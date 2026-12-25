pkg_check_modules(PRISM_GIO REQUIRED IMPORTED_TARGET gio-2.0)
pkg_check_modules(PRISM_FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)

add_library(prism_svc STATIC
    frame_codec.cpp
    uds_transport.cpp
    worker_pool.cpp
    client_connection.cpp
    service_provider.cpp
    sqlite_store.cpp
    peer_authority.cpp
    trust_policy.cpp
    xdg_mime.cpp
    session_grants.cpp
    broker_service.cpp
    settings_service.cpp
    fs_service.cpp
    fonts_service.cpp
    shell_service.cpp
    shortcuts_service.cpp
    presets_codec.cpp
    presets_store.cpp
    presets_service.cpp
    hardware_profile_loader.cpp
    hardware_telemetry.cpp
    system_service.cpp
    apps_service.cpp
    remote_proxy_module.cpp
    daemon_dynamic_bus.cpp
    daemon_server.cpp
)

target_include_directories(prism_svc PUBLIC
    "${CMAKE_SOURCE_DIR}/prism/include"
)

target_link_libraries(prism_svc
    PUBLIC
        prism_protocols
        nlohmann_json::nlohmann_json
        Threads::Threads
        ${CMAKE_DL_LIBS}
    PRIVATE
        PkgConfig::PRISM_GIO
        PkgConfig::PRISM_FONTCONFIG
)

set_target_properties(prism_svc PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)

add_executable(prismd
    prismd_main.cpp
)

target_link_libraries(prismd PRIVATE
    prism_svc
)

set_target_properties(prismd PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

add_custom_command(TARGET prismd POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/share/prism/svc/trust.d"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/resources/svc/trust.d"
        "${CMAKE_BINARY_DIR}/share/prism/svc/trust.d"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/share/prism/svc/hardware.d"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/resources/svc/hardware.d"
        "${CMAKE_BINARY_DIR}/share/prism/svc/hardware.d"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/share/prism/svc/presets.d"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/resources/svc/presets.d"
        "${CMAKE_BINARY_DIR}/share/prism/svc/presets.d"
    COMMENT "Syncing prismd trust.d, hardware.d, and presets.d manifests to build tree"
)

if(COMMAND prism_add_mcp_provider)
    prism_add_mcp_provider(
        ID prismd
        MANIFEST_DIR "${CMAKE_CURRENT_LIST_DIR}/mcp"
        SOURCES mcp_provider.cpp
        LINK_LIBRARIES prism_svc
    )
endif()
