# Syntax is shared by the client and theme compilers, with no Scene dependency.
add_library(prism_dsl_syntax STATIC
    ../runtime/dsl_syntax.cpp ../runtime/dsl_document.cpp ../src/compiler/lexer.cpp)
target_link_libraries(prism_dsl_syntax PUBLIC prism_contracts)
target_include_directories(prism_dsl_syntax PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")

add_library(prism_theme_domain STATIC theme_domain.cpp theme_domain_tokens.cpp theme_domain_style.cpp)
target_link_libraries(prism_theme_domain PUBLIC prism_theme_contract prism_dsl_domain)
target_compile_features(prism_theme_domain PUBLIC cxx_std_20)

add_library(prism_motion_domain STATIC motion_domain.cpp)
target_link_libraries(prism_motion_domain PUBLIC prism_theme_contract prism_dsl_domain)
target_compile_features(prism_motion_domain PUBLIC cxx_std_20)

add_library(prism_theme_compiler STATIC compiler.cpp motion_compiler.cpp author_frontend.cpp)
target_link_libraries(prism_theme_compiler PUBLIC prism_theme_contract prism_theme_domain prism_motion_domain PRIVATE prism_frontend_compilation)
target_include_directories(prism_theme_compiler PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")

# Preserve package-relative module and resource paths; entries remain theme/motion.prism.
foreach(PRISM_AUTHOR_KIND IN ITEMS themes motions)
    set(PRISM_AUTHOR_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../resources/${PRISM_AUTHOR_KIND}")
    file(GLOB_RECURSE PRISM_AUTHOR_FILES CONFIGURE_DEPENDS LIST_DIRECTORIES false
        "${PRISM_AUTHOR_ROOT}/*")
    list(SORT PRISM_AUTHOR_FILES)
    foreach(PRISM_AUTHOR_SOURCE IN LISTS PRISM_AUTHOR_FILES)
        file(RELATIVE_PATH PRISM_AUTHOR_PATH "${PRISM_AUTHOR_ROOT}" "${PRISM_AUTHOR_SOURCE}")
        get_filename_component(PRISM_AUTHOR_DIRECTORY "${PRISM_AUTHOR_PATH}" DIRECTORY)
        configure_file("${PRISM_AUTHOR_SOURCE}"
            "${CMAKE_BINARY_DIR}/share/prism/${PRISM_AUTHOR_KIND}/${PRISM_AUTHOR_PATH}" COPYONLY)
        install(FILES "${PRISM_AUTHOR_SOURCE}"
            DESTINATION "share/prism/${PRISM_AUTHOR_KIND}/${PRISM_AUTHOR_DIRECTORY}")
    endforeach()
endforeach()
