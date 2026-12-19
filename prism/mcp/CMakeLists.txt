# Shared lightweight provider SDK linked by backend MCP plugins & UDS services.
add_library(prism_mcp_provider_sdk STATIC
    provider_sdk.cpp
)
target_include_directories(prism_mcp_provider_sdk
    PUBLIC
        "${CMAKE_SOURCE_DIR}/prism/include"
)
target_link_libraries(prism_mcp_provider_sdk
    PUBLIC
        nlohmann_json::nlohmann_json
)
target_compile_features(prism_mcp_provider_sdk PUBLIC cxx_std_20)
set_target_properties(prism_mcp_provider_sdk PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Pure domain-agnostic MCP JSON-RPC 2.0 gateway (zero backend library dependencies!).
add_library(prism_mcp_gateway STATIC
    gateway_types.cpp
    gateway_manifest.cpp
    provider_host.cpp
    mcp_server.cpp
)
target_include_directories(prism_mcp_gateway PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(prism_mcp_gateway
    PUBLIC
        prism_mcp_provider_sdk
        nlohmann_json::nlohmann_json
        ${CMAKE_DL_LIBS}
)
target_compile_features(prism_mcp_gateway PUBLIC cxx_std_20)

add_executable(prism-mcp main.cpp)
target_include_directories(prism-mcp PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(prism-mcp PRIVATE prism_mcp_gateway)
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
