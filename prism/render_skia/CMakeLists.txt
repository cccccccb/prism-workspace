set(PRISM_SKIA_ROOT "" CACHE PATH "Pinned Skia source/build root")
set(PRISM_SKIA_VARIANT "PrismCPU" CACHE STRING "Skia GN output variant")
if(NOT PRISM_SKIA_ROOT)
    message(STATUS "Skia renderer disabled (set PRISM_SKIA_ROOT)")
    return()
endif()
set(PRISM_SKIA_LIBRARY "${PRISM_SKIA_ROOT}/out/${PRISM_SKIA_VARIANT}/libskia.a")
if(NOT EXISTS "${PRISM_SKIA_ROOT}/include/core/SkCanvas.h" OR NOT EXISTS "${PRISM_SKIA_LIBRARY}")
    message(FATAL_ERROR "Skia headers or ${PRISM_SKIA_LIBRARY} missing; build pinned Skia first")
endif()
foreach(SKIA_SUPPORT_LIBRARY IN ITEMS libskcms.a libwuffs.a)
    if(NOT EXISTS "${PRISM_SKIA_ROOT}/out/${PRISM_SKIA_VARIANT}/${SKIA_SUPPORT_LIBRARY}")
        message(FATAL_ERROR "Missing Skia support archive ${SKIA_SUPPORT_LIBRARY}")
    endif()
endforeach()
pkg_check_modules(PRISM_FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)
pkg_check_modules(PRISM_SKIA_PNG REQUIRED IMPORTED_TARGET libpng)

function(prism_add_vendored_lunasvg)
    if(TARGET lunasvg)
        return()
    endif()
    set(BUILD_SHARED_LIBS OFF)
    set(USE_SYSTEM_PLUTOVG OFF)
    set(LUNASVG_BUILD_EXAMPLES OFF)
    set(LUNASVG_DISABLE_LOAD_SYSTEM_FONTS ON)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    add_subdirectory("${CMAKE_SOURCE_DIR}/deps/lunasvg" "${CMAKE_BINARY_DIR}/deps/lunasvg" EXCLUDE_FROM_ALL)
    set_target_properties(lunasvg plutovg PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_options(lunasvg PRIVATE -w)
    target_compile_options(plutovg PRIVATE -w)
endfunction()

prism_add_vendored_lunasvg()

add_library(prism_skia_raster STATIC raster_renderer.cpp resource_table.cpp icon_theme_loader.cpp
    icon_svg_codec.cpp render_geometry.cpp display_list_damage.cpp opacity_layers.cpp
    contour_renderer.cpp paint_replay.cpp paint_replay_plan.cpp prepared_paint.cpp)
target_include_directories(prism_skia_raster PRIVATE "${PRISM_SKIA_ROOT}")
target_include_directories(prism_skia_raster PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
target_link_libraries(prism_skia_raster PUBLIC prism_client_scene prism_display_list_contract
    prism_png_codec nlohmann_json::nlohmann_json
    "${PRISM_SKIA_LIBRARY}"
    "${PRISM_SKIA_ROOT}/out/${PRISM_SKIA_VARIANT}/libskcms.a"
    "${PRISM_SKIA_ROOT}/out/${PRISM_SKIA_VARIANT}/libwuffs.a"
    PkgConfig::PRISM_FONTCONFIG PkgConfig::PRISM_SKIA_PNG
    PRIVATE lunasvg::lunasvg)

if(PRISM_ENABLE_GLES)
    if(NOT PRISM_SKIA_VARIANT STREQUAL "PrismGLES")
        message(FATAL_ERROR "PRISM_ENABLE_GLES requires PRISM_SKIA_VARIANT=PrismGLES")
    endif()
    pkg_check_modules(PRISM_GLES_RENDER REQUIRED IMPORTED_TARGET glesv2)
    pkg_check_modules(PRISM_EGL_RENDER REQUIRED IMPORTED_TARGET egl)
    pkg_check_modules(PRISM_GLX_LINK REQUIRED IMPORTED_TARGET gl)
    add_library(prism_skia_gles STATIC gles_renderer.cpp gles_images.cpp paint_layer_plan.cpp
        paint_layer_cache.cpp)
    target_include_directories(prism_skia_gles PRIVATE "${PRISM_SKIA_ROOT}")
    target_include_directories(prism_skia_gles PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../include")
    target_link_libraries(prism_skia_gles PUBLIC prism_skia_raster
        PkgConfig::PRISM_GLES_RENDER PkgConfig::PRISM_EGL_RENDER PkgConfig::PRISM_GLX_LINK)
endif()
