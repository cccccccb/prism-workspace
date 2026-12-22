# Pure app-side cross-process message bus: zero daemon or service-implementation dependencies.
add_library(prism_app_ipc STATIC
    message_bus.cpp
)

target_include_directories(prism_app_ipc PUBLIC
    "${CMAKE_SOURCE_DIR}/prism/include"
)

target_link_libraries(prism_app_ipc PUBLIC
    prism_contracts
    prism_protocols
    nlohmann_json::nlohmann_json
)

set_target_properties(prism_app_ipc PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)
