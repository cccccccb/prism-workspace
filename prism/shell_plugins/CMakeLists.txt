add_executable(prism-shell-plugins
    wm_status_client.cpp
    system_probes.cpp
    plugins/clock_plugin.cpp
    plugins/ai_presence_plugin.cpp
    plugins/system_health_plugin.cpp
    plugins/volume_plugin.cpp
    plugins/network_plugin.cpp
    plugins/input_dnd_plugin.cpp
    plugins/power_plugin.cpp
    plugins/control_center_plugin.cpp
    builtin_plugins.cpp
    plugin_daemon.cpp
    main.cpp
)

target_include_directories(prism-shell-plugins PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}"
)

target_link_libraries(prism-shell-plugins PRIVATE
    prism_svc
    nlohmann_json::nlohmann_json
)

target_compile_features(prism-shell-plugins PRIVATE cxx_std_20)

set_target_properties(prism-shell-plugins PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
