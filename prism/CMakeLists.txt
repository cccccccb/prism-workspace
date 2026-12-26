cmake_minimum_required(VERSION 3.22)
project(prism_framework
    VERSION 0.1.0
    DESCRIPTION "Prism Core Framework: Decoupled Wayland Window Manager & Application Runtime"
    LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 1. Core library: libprism_core
add_library(prism_core
    src/core/logging.cpp
    src/ipc/channel.cpp
    src/ipc/ipc_server.cpp
    src/layout/fluid_split_strategy.cpp
    src/layout/fullscreen_strategy.cpp
    src/layout/mission_control_strategy.cpp
    src/wm/window.cpp
    src/wm/compositor.cpp
    src/wm/wm_options.cpp
    src/wm/wlr_server.cpp
    src/wm/wlr_server_events.cpp
    src/wm/wlr_server_control.cpp
    src/wm/wlr_server_frames.cpp
    src/wm/wlr_output_frame_reuse.cpp
    src/wm/wlr_server_projection.cpp
    src/wm/wlr_surface_projection.cpp
    src/wm/wlr_surface_projection_capture.cpp
    src/wm/wlr_surface_projection_pool.cpp
    src/wm/wlr_surface_projection_affine.cpp
    src/wm/wlr_surface_projection_gpu.cpp
    src/wm/wlr_surface_projection_events.cpp
    src/wm/wlr_server_input.cpp
    src/wm/wlr_server_touch.cpp
    src/wm/wlr_server_views.cpp
    src/wm/wlr_server_layer_shell.cpp
    src/wm/wlr_server_dialog.cpp
    src/wm/wlr_server_dialog_protocol.cpp
    src/wm/wlr_server_popup.cpp
    src/wm/wlr_server_popup_effects.cpp
    src/wm/wlr_server_ipc.cpp
    src/wm/wlr_server_status.cpp
    src/wm/wlr_server_layout.cpp
    src/wm/layout_control.cpp
    src/wm/wlr_server_layout_control.cpp
    src/wm/wlr_server_highlight.cpp
    src/wm/wlr_group_geometry.cpp
    src/wm/wlr_group_geometry_layout.cpp
    src/wm/wlr_surface_geometry.cpp
    src/wm/wlr_server_resize.cpp
    src/wm/wlr_server_group.cpp
    src/wm/wlr_server_overview.cpp
    src/wm/wlr_server_window_ops.cpp
    src/wm/wlr_window_decoration.cpp
    src/wm/wlr_surface_anchors.cpp
    src/wm/wlr_server_workspace_motion.cpp
    src/wm/wlr_shortcuts.cpp
    src/wm/wlr_server_group_input.cpp
    src/wm/wlr_server_surface_coords.cpp
    src/wm/gl_shader_program.cpp
    src/wm/surface_effects.cpp
    src/wm/surface_effects_dependencies.cpp
    src/wm/surface_effects_content.cpp
    src/wm/wlr_material_storage.cpp
    src/wm/wlr_offscreen_allocator.cpp
    src/wm/surface_effects_gpu.cpp
    src/wm/surface_effects_contour.cpp
    src/wm/surface_effects_mask.cpp
    src/wm/surface_effects_update.cpp
    src/wm/effect_dependencies.cpp
    src/wm/layer_manager.cpp
    src/decoration/tiling_decoration_spec.cpp
    src/decoration/tiling_window_decorator.cpp
    src/decoration/tiling_drag_manager.cpp
    src/decoration/motion_controller.cpp
    src/tree/tree_node.cpp
    src/tree/tree_container.cpp
    src/tree/tree_workspace.cpp
    src/tree/tree_engine.cpp
    src/tree/tree_presets.cpp
    src/tree/tree_topology.cpp
    src/tree/tree_minimize.cpp
    src/tree/tree_layout_templates.cpp
    src/tree/tree_constraints.cpp
    src/tree/tree_boundary.cpp
    src/tree/tree_snapshot.cpp
)
set(XDG_SHELL_PROTOCOL_HEADER "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell-protocol.h")
add_custom_command(
    OUTPUT "${XDG_SHELL_PROTOCOL_HEADER}"
    COMMAND "${WAYLAND_SCANNER}" server-header
            "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml"
            "${XDG_SHELL_PROTOCOL_HEADER}"
    DEPENDS "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml"
    VERBATIM
)
set(LAYER_SHELL_PROTOCOL_HEADER "${CMAKE_CURRENT_BINARY_DIR}/wlr-layer-shell-unstable-v1-protocol.h")
add_custom_command(
    OUTPUT "${LAYER_SHELL_PROTOCOL_HEADER}"
    COMMAND "${WAYLAND_SCANNER}" server-header
            "${CMAKE_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml"
            "${LAYER_SHELL_PROTOCOL_HEADER}"
    DEPENDS "${CMAKE_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml"
    VERBATIM
)
add_custom_target(prism_wayland_protocol_headers
    DEPENDS "${XDG_SHELL_PROTOCOL_HEADER}" "${LAYER_SHELL_PROTOCOL_HEADER}")
add_dependencies(prism_core prism_wayland_protocol_headers)
# wlroots 0.18 exposes C99 [static N] array parameters and C++ keyword 'namespace'
# in public C headers. Mirror only the affected headers for C++20 compilation.
set(WLROOTS_CPP_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/wlroots_cpp")
foreach(WLROOTS_HEADER IN ITEMS wlr_buffer.h wlr_scene.h wlr_matrix.h wlr_layer_shell_v1.h)
    set(WLROOTS_HEADER_SOURCE "${WLROOTS_HEADER_ROOT}/wlr/types/${WLROOTS_HEADER}")
    file(READ "${WLROOTS_HEADER_SOURCE}" WLROOTS_HEADER_TEXT)
    string(REGEX REPLACE "\\[static ([0-9]+)\\]" "[\\1]" WLROOTS_HEADER_TEXT "${WLROOTS_HEADER_TEXT}")
    if(WLROOTS_HEADER STREQUAL "wlr_layer_shell_v1.h")
        string(REPLACE "char *namespace;" "char *layer_namespace;" WLROOTS_HEADER_TEXT "${WLROOTS_HEADER_TEXT}")
    endif()
    file(MAKE_DIRECTORY "${WLROOTS_CPP_INCLUDE_DIR}/wlr/types")
    file(CONFIGURE OUTPUT "${WLROOTS_CPP_INCLUDE_DIR}/wlr/types/${WLROOTS_HEADER}"
        CONTENT "${WLROOTS_HEADER_TEXT}" @ONLY)
endforeach()
target_include_directories(prism_core PUBLIC 
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_BINARY_DIR}
    ${WLROOTS_CPP_INCLUDE_DIR}
    ${WAYLAND_SERVER_INCLUDE_DIRS}
    ${DRM_INCLUDE_DIRS}
    ${EGL_INCLUDE_DIRS}
    ${GBM_INCLUDE_DIRS}
    ${LIBINPUT_INCLUDE_DIRS}
    ${UDEV_INCLUDE_DIRS}
    ${PIXMAN_INCLUDE_DIRS}
    ${XKBCOMMON_INCLUDE_DIRS}
)
target_link_libraries(prism_core PUBLIC
    prism_contracts
    prism_layout_templates
    prism_surface_effect_contract
    prism_animation_core
    prism_surface_protocol
    Threads::Threads
    rt
    PkgConfig::WLROOTS
    ${WAYLAND_SERVER_LIBRARIES}
    ${DRM_LIBRARIES}
    ${EGL_LIBRARIES}
    ${GBM_LIBRARIES}
    ${LIBINPUT_LIBRARIES}
    ${UDEV_LIBRARIES}
    ${PIXMAN_LIBRARIES}
    ${XKBCOMMON_LIBRARIES}
)
include(GNUInstallDirs)
target_compile_definitions(prism_core PRIVATE
    PRISM_INSTALL_SHADER_DIR="${CMAKE_INSTALL_FULL_DATADIR}/prism/shaders"
    PRISM_SOURCE_SHADER_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src/wm/shaders"
)

set(PRISM_WM_SHADER_FILES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/wm/shaders/fullscreen.vert"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/wm/shaders/kawase_down.frag"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/wm/shaders/kawase_up.frag"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/wm/shaders/surface_material.frag"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/wm/shaders/projection.vert"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/wm/shaders/projection.frag"
)
set(PRISM_WM_STAGED_SHADERS)
find_program(PRISM_GLSLANG_VALIDATOR glslangValidator)
foreach(SHADER_FILE IN LISTS PRISM_WM_SHADER_FILES)
    get_filename_component(SHADER_NAME "${SHADER_FILE}" NAME)
    set(STAGED_SHADER "${CMAKE_BINARY_DIR}/share/prism/shaders/${SHADER_NAME}")
    if(PRISM_GLSLANG_VALIDATOR)
        add_custom_command(
            OUTPUT "${STAGED_SHADER}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/share/prism/shaders"
            COMMAND "${PRISM_GLSLANG_VALIDATOR}" "${SHADER_FILE}"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${SHADER_FILE}" "${STAGED_SHADER}"
            DEPENDS "${SHADER_FILE}"
            COMMENT "Validating and staging WM GLSL shader ${SHADER_NAME}"
            VERBATIM
        )
    else()
        add_custom_command(
            OUTPUT "${STAGED_SHADER}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/share/prism/shaders"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${SHADER_FILE}" "${STAGED_SHADER}"
            DEPENDS "${SHADER_FILE}"
            COMMENT "Staging WM GLSL shader ${SHADER_NAME}"
            VERBATIM
        )
    endif()
    list(APPEND PRISM_WM_STAGED_SHADERS "${STAGED_SHADER}")
endforeach()
add_custom_target(prism_wm_shaders DEPENDS ${PRISM_WM_STAGED_SHADERS})
add_dependencies(prism_core prism_wm_shaders)

pkg_check_modules(PRISM_WM_GLES REQUIRED IMPORTED_TARGET glesv2)
target_link_libraries(prism_core
    PRIVATE PkgConfig::PRISM_WM_GLES prism_protocols prism_svc
    PUBLIC nlohmann_json::nlohmann_json
)

# A production compositor must never compile client UI parsers or renderers.
get_target_property(PRISM_WM_SOURCES prism_core SOURCES)
file(GLOB PRISM_WM_HEADERS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/prism/wm/*.hpp")
list(APPEND PRISM_WM_SOURCES ${PRISM_WM_HEADERS})
foreach(PRISM_WM_SOURCE IN LISTS PRISM_WM_SOURCES)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/${PRISM_WM_SOURCE}" PRISM_WM_SOURCE_TEXT)
    if(PRISM_WM_SOURCE_TEXT MATCHES "#include [<\"](prism/(compiler|scene|sdk|render|render_skia|runtime|gui)/|imgui|include/core/Sk)")
        message(FATAL_ERROR "Client UI dependency in compositor source: ${PRISM_WM_SOURCE}")
    endif()
endforeach()

# Launcher/invoker are independent launch targets in prism/launcher_runtime.

# 6. Compositor: prism-wm (Window Manager & Compositor Core)
add_executable(prism-wm
    src/wm/main.cpp
)
target_include_directories(prism-wm PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(prism-wm PRIVATE prism_core)


# 8. IPC Control Utility: prism-msg (Swaymsg-like IPC controller)
add_executable(prism-msg
    src/tools/prism_msg.cpp
)
target_include_directories(prism-msg PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(prism-msg PRIVATE prism_launch_client prism_theme_compiler nlohmann_json::nlohmann_json)

target_link_libraries(prism_core PUBLIC prism_control)

set_target_properties(prism-wm PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
