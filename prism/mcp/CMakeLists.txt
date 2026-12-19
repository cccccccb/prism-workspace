add_library(prism_mcp_core STATIC
    mcp_types.cpp
    mcp_catalog.cpp
    prism_bridge.cpp
    prism_bridge_inspect.cpp
    prism_bridge_capture.cpp
    mcp_tools.cpp
    mcp_tools_app.cpp
    mcp_server.cpp
)
target_include_directories(prism_mcp_core PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(prism_mcp_core
    PUBLIC
        prism_svc
        prism_launch_client
        prism_lumen_runtime
        prism_capture_contract
        nlohmann_json::nlohmann_json
)
target_compile_features(prism_mcp_core PUBLIC cxx_std_20)

add_executable(prism-mcp main.cpp)
target_include_directories(prism-mcp PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(prism-mcp PRIVATE prism_mcp_core)
set_target_properties(prism-mcp PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

set(PRISM_MCP_RESOURCE_ROOT "${CMAKE_SOURCE_DIR}/resources/mcp")
file(GLOB_RECURSE PRISM_MCP_RESOURCES CONFIGURE_DEPENDS "${PRISM_MCP_RESOURCE_ROOT}/*")
foreach(PRISM_MCP_FILE IN LISTS PRISM_MCP_RESOURCES)
    file(RELATIVE_PATH PRISM_MCP_REL "${PRISM_MCP_RESOURCE_ROOT}" "${PRISM_MCP_FILE}")
    configure_file("${PRISM_MCP_FILE}" "${CMAKE_BINARY_DIR}/share/prism/mcp/${PRISM_MCP_REL}" COPYONLY)
endforeach()

install(DIRECTORY "${PRISM_MCP_RESOURCE_ROOT}/"
    DESTINATION "share/prism/mcp"
)
