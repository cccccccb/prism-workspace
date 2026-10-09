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

add_library(prism_theme_compiler STATIC compiler.cpp motion_compiler.cpp)
target_link_libraries(prism_theme_compiler PUBLIC prism_theme_contract prism_theme_domain prism_motion_domain PRIVATE prism_dsl_syntax)
target_include_directories(prism_theme_compiler PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")

# New authored packages join the catalog without renderer or CMake branches.
file(GLOB PRISM_THEME_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/../../resources/themes/*/theme.prism")
list(SORT PRISM_THEME_SOURCES)
foreach(PRISM_THEME_SOURCE IN LISTS PRISM_THEME_SOURCES)
    get_filename_component(PRISM_THEME_DIRECTORY "${PRISM_THEME_SOURCE}" DIRECTORY)
    get_filename_component(PRISM_THEME "${PRISM_THEME_DIRECTORY}" NAME)
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/share/prism/themes/${PRISM_THEME}")
    configure_file("${PRISM_THEME_SOURCE}"
        "${CMAKE_BINARY_DIR}/share/prism/themes/${PRISM_THEME}/theme.prism" COPYONLY)
    install(FILES "${PRISM_THEME_SOURCE}"
        DESTINATION "share/prism/themes/${PRISM_THEME}")
endforeach()

file(GLOB PRISM_MOTION_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/../../resources/motions/*/motion.prism")
foreach(PRISM_MOTION_SOURCE IN LISTS PRISM_MOTION_SOURCES)
    get_filename_component(PRISM_MOTION_DIRECTORY "${PRISM_MOTION_SOURCE}" DIRECTORY)
    get_filename_component(PRISM_MOTION "${PRISM_MOTION_DIRECTORY}" NAME)
    configure_file("${PRISM_MOTION_SOURCE}"
        "${CMAKE_BINARY_DIR}/share/prism/motions/${PRISM_MOTION}/motion.prism" COPYONLY)
    install(FILES "${PRISM_MOTION_SOURCE}" DESTINATION "share/prism/motions/${PRISM_MOTION}")
endforeach()
