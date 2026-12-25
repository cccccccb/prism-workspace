cmake_minimum_required(VERSION 3.22)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(prism_lumen_project LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    find_package(nlohmann_json 3.11 REQUIRED)
endif()

add_library(prism_lumen STATIC
    sha256.cpp
    catalog.cpp
    lexer.cpp
    parser.cpp
    parser_behavior.cpp
    parser_model.cpp
    parser_expr.cpp
    module_loader.cpp
    expr_compiler.cpp
    reactive_expr_compiler.cpp
    lowerer_decls.cpp
    lowerer_behavior.cpp
    lowerer_model.cpp
    lowerer_nodes.cpp
    lowerer_chunks.cpp
    pir_codec.cpp
    pir_codec_reactive.cpp
    pir_codec_model.cpp
    cpp_emitter.cpp
    report_json.cpp
    compiler.cpp
)
target_include_directories(prism_lumen PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
target_link_libraries(prism_lumen PRIVATE nlohmann_json::nlohmann_json)
if(TARGET prism_theme_contract)
    target_link_libraries(prism_lumen PUBLIC prism_theme_contract)
endif()
target_compile_features(prism_lumen PUBLIC cxx_std_20)

add_executable(prismc prismc_main.cpp)
target_link_libraries(prismc PRIVATE prism_lumen)
target_compile_features(prismc PRIVATE cxx_std_20)
set_target_properties(prismc PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_library(prism_lumen_runtime STATIC
    runtime_expr_vm.cpp
    runtime_state_binder.cpp
    runtime_model_eval.cpp
    runtime_session.cpp
    runtime_blueprint.cpp
    runtime_blueprint_reactive.cpp
    runtime_scene_patch.cpp
    host_inspect.cpp
)
target_include_directories(prism_lumen_runtime PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
target_link_libraries(prism_lumen_runtime PUBLIC prism_lumen nlohmann_json::nlohmann_json)
target_compile_features(prism_lumen_runtime PUBLIC cxx_std_20)

if(COMMAND prism_add_mcp_provider)
    prism_add_mcp_provider(
        ID lumen
        MANIFEST_DIR "${CMAKE_CURRENT_LIST_DIR}/mcp"
        SOURCES mcp_provider.cpp
        LINK_LIBRARIES prism_lumen_runtime
    )
endif()
