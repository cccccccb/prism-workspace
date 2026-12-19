add_library(prism_capture_contract STATIC
    capture_contract.cpp
)
target_include_directories(prism_capture_contract
    PUBLIC
        "${CMAKE_SOURCE_DIR}/prism/include"
)
target_link_libraries(prism_capture_contract
    PUBLIC
        nlohmann_json::nlohmann_json
)
target_compile_features(prism_capture_contract PUBLIC cxx_std_20)

if(PRISM_BUILD_COMPOSITOR)
    find_package(Threads REQUIRED)
    pkg_check_modules(PRISM_CAPTURE_WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
    pkg_check_modules(PRISM_CAPTURE_PNG REQUIRED IMPORTED_TARGET libpng)
    pkg_check_modules(PRISM_CAPTURE_TURBOJPEG QUIET IMPORTED_TARGET libturbojpeg)

    set(PRISM_CAPTURE_SCREENCOPY_XML "${CMAKE_SOURCE_DIR}/protocols/wlr-screencopy-unstable-v1.xml")
    set(PRISM_CAPTURE_SCREENCOPY_HEADER "${CMAKE_CURRENT_BINARY_DIR}/wlr-screencopy-unstable-v1-client-protocol.h")
    set(PRISM_CAPTURE_SCREENCOPY_CODE "${CMAKE_CURRENT_BINARY_DIR}/wlr-screencopy-unstable-v1-protocol.c")
    add_custom_command(
        OUTPUT "${PRISM_CAPTURE_SCREENCOPY_HEADER}" "${PRISM_CAPTURE_SCREENCOPY_CODE}"
        COMMAND "${WAYLAND_SCANNER}" client-header "${PRISM_CAPTURE_SCREENCOPY_XML}" "${PRISM_CAPTURE_SCREENCOPY_HEADER}"
        COMMAND "${WAYLAND_SCANNER}" private-code "${PRISM_CAPTURE_SCREENCOPY_XML}" "${PRISM_CAPTURE_SCREENCOPY_CODE}"
        DEPENDS "${PRISM_CAPTURE_SCREENCOPY_XML}"
        VERBATIM
    )

    add_executable(prism-captured
        capture_shm.cpp
        capture_wayland.cpp
        capture_encode.cpp
        capture_pipeline.cpp
        capture_server.cpp
        main.cpp
        "${PRISM_CAPTURE_SCREENCOPY_HEADER}"
        "${PRISM_CAPTURE_SCREENCOPY_CODE}"
    )
    target_include_directories(prism-captured
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}"
            "${CMAKE_CURRENT_BINARY_DIR}"
    )
    target_link_libraries(prism-captured
        PRIVATE
            prism_capture_contract
            prism_mcp_provider_sdk
            Threads::Threads
            PkgConfig::PRISM_CAPTURE_WAYLAND_CLIENT
            PkgConfig::PRISM_CAPTURE_PNG
    )
    if(PRISM_CAPTURE_TURBOJPEG_FOUND)
        target_compile_definitions(prism-captured PRIVATE PRISM_CAPTURE_HAS_TURBOJPEG=1)
        target_link_libraries(prism-captured PRIVATE PkgConfig::PRISM_CAPTURE_TURBOJPEG)
        message(STATUS "prism-captured: libturbojpeg detected; hardware-accelerated JPEG enabled")
    else()
        message(STATUS "prism-captured: libturbojpeg not found; building with PNG fast/compressed encoders")
    endif()
    target_compile_features(prism-captured PRIVATE cxx_std_20)
    set_target_properties(prism-captured PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

if(COMMAND prism_add_mcp_provider)
    prism_add_mcp_provider(
        ID capture
        MANIFEST_DIR "${CMAKE_CURRENT_LIST_DIR}/mcp"
    )
endif()
