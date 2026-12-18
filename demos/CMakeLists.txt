if(TARGET prism-app-host)
    set_target_properties(prism-app-host PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

add_subdirectory(demo_player player-module)
add_subdirectory(demo_settings settings-module)
