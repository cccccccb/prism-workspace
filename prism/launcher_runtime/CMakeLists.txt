add_library(prism_launcher_runtime STATIC
    authority_client.cpp
    service.cpp
    service_requests.cpp
    service_theme.cpp
    service_control.cpp
    service_layout.cpp
    service_presets.cpp
    service_workers.cpp
    service_loop.cpp)
target_link_libraries(prism_launcher_runtime PUBLIC prism_launch prism_theme_compiler prism_task_budget prism_svc PRIVATE nlohmann_json::nlohmann_json)
add_executable(prism-launcher main.cpp)
target_link_libraries(prism-launcher PRIVATE prism_launcher_runtime)
add_executable(prism-invoker invoker.cpp)
target_link_libraries(prism-invoker PRIVATE prism_launch_client)
set_target_properties(prism-launcher prism-invoker PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_executable(prism-session-runtime session.cpp session_manifest.cpp session_orchestrator.cpp)
target_include_directories(prism-session-runtime PRIVATE "${PROJECT_SOURCE_DIR}/prism/include")
target_link_libraries(prism-session-runtime PRIVATE nlohmann_json::nlohmann_json)
set_target_properties(prism-session-runtime PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
add_custom_command(TARGET prism-session-runtime POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/share/prism/session/services.d"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${PROJECT_SOURCE_DIR}/resources/sessions/services.d"
        "${CMAKE_BINARY_DIR}/share/prism/session/services.d"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/share/prism/session/autostart.d"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${PROJECT_SOURCE_DIR}/resources/sessions/autostart.d"
        "${CMAKE_BINARY_DIR}/share/prism/session/autostart.d"
    COMMENT "Syncing session service and autostart manifests to build tree"
)

if(COMMAND prism_add_mcp_provider)
    prism_add_mcp_provider(
        ID wm
        MANIFEST_DIR "${CMAKE_CURRENT_LIST_DIR}/mcp"
        SOURCES mcp_provider.cpp mcp_provider_theme.cpp
        LINK_LIBRARIES prism_launch_client prism_theme_compiler
    )
endif()
