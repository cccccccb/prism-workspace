# PrismMcpProvider.cmake
# Registers a self-contained Prism MCP provider package containing:
#   - Frontend manifest & docs (manifest.json, optional guides/, prompts/)
#   - Optional backend execution plugin (.so) for transport="plugin"

function(prism_add_mcp_provider)
    cmake_parse_arguments(ARG "" "ID;MANIFEST_DIR;OUTPUT_NAME" "SOURCES;LINK_LIBRARIES;INCLUDE_DIRS" ${ARGN})
    if(NOT ARG_ID)
        message(FATAL_ERROR "prism_add_mcp_provider requires ID")
    endif()
    if(NOT ARG_MANIFEST_DIR)
        message(FATAL_ERROR "prism_add_mcp_provider(${ARG_ID}) requires MANIFEST_DIR")
    endif()

    set(_build_dir "${CMAKE_BINARY_DIR}/share/prism/mcp/providers/${ARG_ID}")
    set(_install_dir "share/prism/mcp/providers/${ARG_ID}")

    file(GLOB_RECURSE _frontend_files CONFIGURE_DEPENDS "${ARG_MANIFEST_DIR}/*")
    foreach(_src IN LISTS _frontend_files)
        file(RELATIVE_PATH _rel "${ARG_MANIFEST_DIR}" "${_src}")
        configure_file("${_src}" "${_build_dir}/${_rel}" COPYONLY)
    endforeach()

    install(DIRECTORY "${ARG_MANIFEST_DIR}/"
        DESTINATION "${_install_dir}"
    )

    if(ARG_SOURCES)
        set(_target "prism_mcp_provider_${ARG_ID}")
        if(ARG_OUTPUT_NAME)
            set(_out_name "${ARG_OUTPUT_NAME}")
        else()
            set(_out_name "prism_mcp_${ARG_ID}")
        endif()

        add_library("${_target}" MODULE ${ARG_SOURCES})
        target_compile_features("${_target}" PRIVATE cxx_std_20)
        target_link_libraries("${_target}" PRIVATE prism_mcp_provider_sdk ${ARG_LINK_LIBRARIES})
        if(ARG_INCLUDE_DIRS)
            target_include_directories("${_target}" PRIVATE ${ARG_INCLUDE_DIRS})
        endif()
        set_target_properties("${_target}" PROPERTIES
            PREFIX ""
            OUTPUT_NAME "${_out_name}"
            LIBRARY_OUTPUT_DIRECTORY "${_build_dir}"
            CXX_VISIBILITY_PRESET hidden
        )
        install(TARGETS "${_target}"
            LIBRARY DESTINATION "${_install_dir}"
        )
    endif()
endfunction()
