# Packages contain Lumen UI (.prism/.pir), assets, and pure business modules;
# prism-app-host owns UI rendering and service-bus integration.
set(PRISM_HOST_PRISMC "" CACHE FILEPATH "Host prismc executable for cross-compilation")

function(prism_resolve_prismc out_var)
    if(PRISM_HOST_PRISMC AND EXISTS "${PRISM_HOST_PRISMC}")
        set(${out_var} "${PRISM_HOST_PRISMC}" PARENT_SCOPE)
    elseif(NOT CMAKE_CROSSCOMPILING AND TARGET prismc)
        set(${out_var} "$<TARGET_FILE:prismc>" PARENT_SCOPE)
    else()
        find_program(_prism_host_prismc NAMES prismc)
        if(_prism_host_prismc)
            set(${out_var} "${_prism_host_prismc}" PARENT_SCOPE)
        else()
            set(${out_var} "" PARENT_SCOPE)
        endif()
    endif()
endfunction()

function(prism_add_lumen_app)
    cmake_parse_arguments(ARG ""
        "TARGET;APP_ID;MODULE_NAME;ENTRY_PRISM;PREVIEW_PRISM;DECORATION_PRISM;CONTRACT_NAMESPACE;CONTRACT_HEADER"
        "SOURCES;LIBS;UI_FILES;ASSETS"
        ${ARGN})

    set(package "${CMAKE_BINARY_DIR}/share/prism/apps/${ARG_APP_ID}")
    set(gen_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
    file(MAKE_DIRECTORY "${package}/assets" "${gen_dir}")

    set(contract_out "${gen_dir}/${ARG_CONTRACT_HEADER}")
    set(pir_out "${package}/app.pir")
    set(decoration_pir_out "${package}/decoration.pir")

    prism_resolve_prismc(prismc_bin)
    if(prismc_bin)
        set(ui_deps "${CMAKE_CURRENT_SOURCE_DIR}/${ARG_ENTRY_PRISM}")
        foreach(ui_file IN LISTS ARG_UI_FILES)
            list(APPEND ui_deps "${CMAKE_CURRENT_SOURCE_DIR}/${ui_file}")
        endforeach()
        file(GLOB_RECURSE prism_std_files CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/resources/std/*.prism")
        list(APPEND ui_deps ${prism_std_files})

        add_custom_command(
            OUTPUT "${contract_out}" "${pir_out}"
            COMMAND "${prismc_bin}" compile "${CMAKE_CURRENT_SOURCE_DIR}/${ARG_ENTRY_PRISM}"
                    --std-root "${CMAKE_SOURCE_DIR}/resources/std"
                    -o "${pir_out}"
            COMMAND "${prismc_bin}" emit-cpp "${CMAKE_CURRENT_SOURCE_DIR}/${ARG_ENTRY_PRISM}"
                    --std-root "${CMAKE_SOURCE_DIR}/resources/std"
                    -o "${contract_out}" --namespace "${ARG_CONTRACT_NAMESPACE}"
            DEPENDS ${ui_deps} "${prismc_bin}"
            COMMENT "Compiling Lumen UI and C++ contract for ${ARG_APP_ID}"
            VERBATIM
        )
        set(gen_outputs "${contract_out}" "${pir_out}")
        if(ARG_DECORATION_PRISM)
            list(APPEND ui_deps "${CMAKE_CURRENT_SOURCE_DIR}/${ARG_DECORATION_PRISM}")
            add_custom_command(
                OUTPUT "${decoration_pir_out}"
                COMMAND "${prismc_bin}" compile "${CMAKE_CURRENT_SOURCE_DIR}/${ARG_DECORATION_PRISM}"
                        --std-root "${CMAKE_SOURCE_DIR}/resources/std"
                        -o "${decoration_pir_out}"
                DEPENDS ${ui_deps} "${prismc_bin}"
                COMMENT "Compiling Lumen decoration UI for ${ARG_APP_ID}"
                VERBATIM
            )
            list(APPEND gen_outputs "${decoration_pir_out}")
        endif()
        add_custom_target(${ARG_TARGET}_lumen_gen ALL DEPENDS ${gen_outputs})
    else()
        message(FATAL_ERROR "prismc not found for ${ARG_APP_ID}; set -DPRISM_HOST_PRISMC=<path>")
    endif()

    add_library(${ARG_TARGET} MODULE ${ARG_SOURCES} "${contract_out}")
    add_dependencies(${ARG_TARGET} ${ARG_TARGET}_lumen_gen)
    target_include_directories(${ARG_TARGET} PRIVATE "${gen_dir}")
    target_link_libraries(${ARG_TARGET} PRIVATE prism_contracts prism_app_ipc ${ARG_LIBS})
    set_target_properties(${ARG_TARGET} PROPERTIES
        PREFIX ""
        OUTPUT_NAME "${ARG_MODULE_NAME}"
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        LIBRARY_OUTPUT_DIRECTORY "${package}"
    )

    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/manifest.json" "${package}/manifest.json" COPYONLY)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${ARG_ENTRY_PRISM}" "${package}/${ARG_ENTRY_PRISM}" COPYONLY)
    if(ARG_PREVIEW_PRISM)
        configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${ARG_PREVIEW_PRISM}" "${package}/${ARG_PREVIEW_PRISM}" COPYONLY)
    endif()
    if(ARG_DECORATION_PRISM)
        configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${ARG_DECORATION_PRISM}" "${package}/${ARG_DECORATION_PRISM}" COPYONLY)
    endif()

    foreach(ui_file IN LISTS ARG_UI_FILES)
        configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${ui_file}" "${package}/${ui_file}" COPYONLY)
    endforeach()

    foreach(asset_file IN LISTS ARG_ASSETS)
        configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${asset_file}" "${package}/${asset_file}" COPYONLY)
    endforeach()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons")
        set(app_icon_out "${package}/assets/icons")
        set(app_icon_stamp "${app_icon_out}/.packed.stamp")
        file(GLOB_RECURSE app_icon_svgs CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/*.svg")
        if(app_icon_svgs)
            add_custom_command(
                OUTPUT "${app_icon_stamp}"
                COMMAND "${PRISM_ICON_PYTHON}" "${CMAKE_SOURCE_DIR}/tools/prism-icon-pack.py"
                        --src "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons"
                        --out "${app_icon_out}"
                        --rsvg-convert "${PRISM_RSVG_CONVERT}"
                        --sizes "24,48"
                        --stamp "${app_icon_stamp}"
                DEPENDS ${app_icon_svgs} "${CMAKE_SOURCE_DIR}/tools/prism-icon-pack.py"
                COMMENT "Preprocessing app-private icons for ${ARG_APP_ID}"
                VERBATIM
            )
            add_custom_target(${ARG_TARGET}_icons_gen ALL DEPENDS "${app_icon_stamp}")
            add_dependencies(${ARG_TARGET} ${ARG_TARGET}_icons_gen)
        endif()
    endif()

    install(TARGETS ${ARG_TARGET} LIBRARY DESTINATION "share/prism/apps/${ARG_APP_ID}")
    install(FILES manifest.json "${ARG_ENTRY_PRISM}" "${pir_out}"
            DESTINATION "share/prism/apps/${ARG_APP_ID}")
    if(ARG_PREVIEW_PRISM)
        install(FILES "${ARG_PREVIEW_PRISM}" DESTINATION "share/prism/apps/${ARG_APP_ID}")
    endif()
    if(ARG_DECORATION_PRISM)
        install(FILES "${decoration_pir_out}" DESTINATION "share/prism/apps/${ARG_APP_ID}")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ui")
        install(DIRECTORY ui DESTINATION "share/prism/apps/${ARG_APP_ID}")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets")
        install(DIRECTORY assets DESTINATION "share/prism/apps/${ARG_APP_ID}")
    else()
        install(DIRECTORY "${package}/assets" DESTINATION "share/prism/apps/${ARG_APP_ID}")
    endif()
endfunction()
