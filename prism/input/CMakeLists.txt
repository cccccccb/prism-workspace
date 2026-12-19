if(PRISM_BUILD_COMPOSITOR)
    pkg_check_modules(PRISM_INPUT_WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
    pkg_check_modules(PRISM_INPUT_XKBCOMMON REQUIRED IMPORTED_TARGET xkbcommon)

    function(prism_input_gen_protocol _xml _stem)
        set(_hdr "${CMAKE_CURRENT_BINARY_DIR}/${_stem}-client-protocol.h")
        set(_src "${CMAKE_CURRENT_BINARY_DIR}/${_stem}-protocol.c")
        add_custom_command(
            OUTPUT "${_hdr}" "${_src}"
            COMMAND "${WAYLAND_SCANNER}" client-header "${_xml}" "${_hdr}"
            COMMAND "${WAYLAND_SCANNER}" private-code "${_xml}" "${_src}"
            DEPENDS "${_xml}"
            VERBATIM
        )
        list(APPEND PRISM_INPUT_PROTO_FILES "${_hdr}" "${_src}")
        set(PRISM_INPUT_PROTO_FILES "${PRISM_INPUT_PROTO_FILES}" PARENT_SCOPE)
    endfunction()

    set(PRISM_INPUT_PROTO_FILES "")
    prism_input_gen_protocol(
        "${CMAKE_SOURCE_DIR}/protocols/virtual-keyboard-unstable-v1.xml"
        "virtual-keyboard-unstable-v1"
    )
    prism_input_gen_protocol(
        "${CMAKE_SOURCE_DIR}/protocols/wlr-virtual-pointer-unstable-v1.xml"
        "wlr-virtual-pointer-unstable-v1"
    )
    prism_input_gen_protocol(
        "${CMAKE_SOURCE_DIR}/protocols/wlr-data-control-unstable-v1.xml"
        "wlr-data-control-unstable-v1"
    )

    add_executable(prism-inputd
        input_wayland.cpp
        input_keyboard.cpp
        input_clipboard.cpp
        input_server.cpp
        input_dispatch.cpp
        main.cpp
        ${PRISM_INPUT_PROTO_FILES}
    )
    target_include_directories(prism-inputd
        PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}"
            "${CMAKE_CURRENT_BINARY_DIR}"
    )
    target_link_libraries(prism-inputd
        PRIVATE
            prism_mcp_provider_sdk
            PkgConfig::PRISM_INPUT_WAYLAND_CLIENT
            PkgConfig::PRISM_INPUT_XKBCOMMON
    )
    target_compile_features(prism-inputd PRIVATE cxx_std_20)
    set_target_properties(prism-inputd PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

if(COMMAND prism_add_mcp_provider)
    prism_add_mcp_provider(
        ID input
        MANIFEST_DIR "${CMAKE_CURRENT_LIST_DIR}/mcp"
    )
endif()
