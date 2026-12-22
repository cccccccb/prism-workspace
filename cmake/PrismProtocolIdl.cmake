find_program(PRISM_PROTO_PYTHON python3 REQUIRED)

# Generate C++20 DTO + Broker descriptor headers from one or more .pidl files.
function(prism_generate_protocols)
    cmake_parse_arguments(ARG "" "TARGET;OUT_DIR" "IDLS" ${ARGN})
    if(NOT ARG_TARGET)
        message(FATAL_ERROR "prism_generate_protocols requires TARGET")
    endif()
    if(NOT ARG_OUT_DIR)
        set(ARG_OUT_DIR "${CMAKE_BINARY_DIR}/prism/generated/include")
    endif()
    if(NOT ARG_IDLS)
        message(FATAL_ERROR "prism_generate_protocols(${ARG_TARGET}) requires at least one IDL")
    endif()

    set(gen_outputs "")
    set(abs_idls "")
    foreach(idl IN LISTS ARG_IDLS)
        get_filename_component(abs_idl "${idl}" ABSOLUTE)
        get_filename_component(stem "${abs_idl}" NAME_WE)
        list(APPEND abs_idls "${abs_idl}")
        list(APPEND gen_outputs
            "${ARG_OUT_DIR}/prism/protocols/${stem}.hpp"
            "${ARG_OUT_DIR}/prism/protocols/${stem}_descriptor.hpp"
        )
    endforeach()

    set(gen_script "${CMAKE_SOURCE_DIR}/tools/prism-proto-gen.py")
    add_custom_command(
        OUTPUT ${gen_outputs}
        COMMAND "${PRISM_PROTO_PYTHON}" "${gen_script}"
                --inputs ${abs_idls}
                --out-dir "${ARG_OUT_DIR}"
                --verify-global
        DEPENDS ${abs_idls} "${gen_script}"
        COMMENT "Generating C++20 protocol headers and Broker descriptors (${ARG_TARGET})"
        VERBATIM
    )

    add_custom_target(${ARG_TARGET}_gen ALL DEPENDS ${gen_outputs})
    add_library(${ARG_TARGET} INTERFACE)
    add_dependencies(${ARG_TARGET} ${ARG_TARGET}_gen)
    target_include_directories(${ARG_TARGET} INTERFACE "${ARG_OUT_DIR}")
endfunction()
