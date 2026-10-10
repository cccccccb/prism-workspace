# Conservative implementation identity: owned frontend implementation and headers,
# build recipes and compiler/target settings. No Markdown, tests or release version.
function(prism_generate_dsl_identity target)
    file(GLOB_RECURSE inputs CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/prism/runtime/*.cpp"
        "${CMAKE_SOURCE_DIR}/prism/runtime/*.hpp"
        "${CMAKE_SOURCE_DIR}/prism/theme/*.cpp"
        "${CMAKE_SOURCE_DIR}/prism/theme/*.hpp"
        "${CMAKE_SOURCE_DIR}/prism/contracts/*.cpp"
        "${CMAKE_SOURCE_DIR}/prism/animation/*.cpp"
        "${CMAKE_SOURCE_DIR}/prism/animation/*.hpp"
        "${CMAKE_SOURCE_DIR}/prism/include/prism/runtime/*.hpp"
        "${CMAKE_SOURCE_DIR}/prism/include/prism/compiler/*.hpp"
        "${CMAKE_SOURCE_DIR}/prism/include/prism/contracts/*.hpp"
        "${CMAKE_SOURCE_DIR}/prism/include/prism/theme/*.hpp"
        "${CMAKE_SOURCE_DIR}/prism/include/prism/animation/*.hpp")
    list(APPEND inputs
        "${CMAKE_SOURCE_DIR}/prism/src/compiler/lexer.cpp"
        "${CMAKE_SOURCE_DIR}/CMakeLists.txt"
        "${CMAKE_SOURCE_DIR}/prism/runtime/CMakeLists.txt"
        "${CMAKE_SOURCE_DIR}/prism/theme/CMakeLists.txt"
        "${CMAKE_SOURCE_DIR}/prism/contracts/CMakeLists.txt"
        "${CMAKE_SOURCE_DIR}/prism/animation/CMakeLists.txt"
        "${CMAKE_CURRENT_FUNCTION_LIST_FILE}")
    list(REMOVE_DUPLICATES inputs)
    list(SORT inputs)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${inputs})

    get_directory_property(options COMPILE_OPTIONS)
    get_directory_property(definitions COMPILE_DEFINITIONS)
    string(TOUPPER "${CMAKE_BUILD_TYPE}" build_type)
    set(settings
        "${CMAKE_CXX_COMPILER_ID};${CMAKE_CXX_COMPILER_VERSION};${CMAKE_SYSTEM_NAME};${CMAKE_SYSTEM_PROCESSOR};${CMAKE_CXX_COMPILER_TARGET};${CMAKE_CXX_FLAGS};${CMAKE_CXX_FLAGS_${build_type}};${options};${definitions};${PRISM_ENABLE_GLES}")
    string(SHA256 settings_hash "${settings}")
    set(manifest "build-settings\t${settings_hash}\n")
    foreach(input IN LISTS inputs)
        file(SHA256 "${input}" digest)
        file(RELATIVE_PATH name "${CMAKE_SOURCE_DIR}" "${input}")
        string(APPEND manifest "${name}\t${digest}\n")
    endforeach()
    string(SHA256 implementation_digest "${manifest}")
    set(output "${CMAKE_CURRENT_BINARY_DIR}/frontend-identity")
    file(MAKE_DIRECTORY "${output}")
    file(CONFIGURE OUTPUT "${output}/inputs.sha256" CONTENT "${manifest}" @ONLY)
    file(CONFIGURE OUTPUT "${output}/prism_frontend_identity.hpp"
        CONTENT "#pragma once\n#define PRISM_DSL_IMPLEMENTATION_DIGEST \"${implementation_digest}\"\n" @ONLY)
    target_include_directories(${target} PRIVATE "${output}")
endfunction()
