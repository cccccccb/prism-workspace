set(PRISM_EFFECT_XML "${CMAKE_SOURCE_DIR}/protocols/prism-surface-effects-v1.xml")
set(PRISM_EFFECT_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/prism-surface-effects-client.h" "${CMAKE_CURRENT_BINARY_DIR}/prism-surface-effects-server.h")
set(PRISM_EFFECT_CODE "${CMAKE_CURRENT_BINARY_DIR}/prism-surface-effects-v1.c")
add_custom_command(OUTPUT ${PRISM_EFFECT_HEADERS} "${PRISM_EFFECT_CODE}"
    COMMAND "${WAYLAND_SCANNER}" client-header "${PRISM_EFFECT_XML}" "${CMAKE_CURRENT_BINARY_DIR}/prism-surface-effects-client.h"
    COMMAND "${WAYLAND_SCANNER}" server-header "${PRISM_EFFECT_XML}" "${CMAKE_CURRENT_BINARY_DIR}/prism-surface-effects-server.h"
    COMMAND "${WAYLAND_SCANNER}" private-code "${PRISM_EFFECT_XML}" "${PRISM_EFFECT_CODE}"
    DEPENDS "${PRISM_EFFECT_XML}" VERBATIM)
add_library(prism_surface_protocol STATIC ${PRISM_EFFECT_HEADERS} "${PRISM_EFFECT_CODE}")
target_include_directories(prism_surface_protocol PUBLIC "${CMAKE_CURRENT_BINARY_DIR}")

set(PRISM_DIALOG_XML "${WAYLAND_PROTOCOLS_DIR}/staging/xdg-dialog/xdg-dialog-v1.xml")
set(PRISM_DIALOG_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/xdg-dialog-v1-client.h" "${CMAKE_CURRENT_BINARY_DIR}/xdg-dialog-v1-server.h")
set(PRISM_DIALOG_CODE "${CMAKE_CURRENT_BINARY_DIR}/xdg-dialog-v1.c")
add_custom_command(OUTPUT ${PRISM_DIALOG_HEADERS} "${PRISM_DIALOG_CODE}"
    COMMAND "${WAYLAND_SCANNER}" client-header "${PRISM_DIALOG_XML}" "${CMAKE_CURRENT_BINARY_DIR}/xdg-dialog-v1-client.h"
    COMMAND "${WAYLAND_SCANNER}" server-header "${PRISM_DIALOG_XML}" "${CMAKE_CURRENT_BINARY_DIR}/xdg-dialog-v1-server.h"
    COMMAND "${WAYLAND_SCANNER}" private-code "${PRISM_DIALOG_XML}" "${PRISM_DIALOG_CODE}"
    DEPENDS "${PRISM_DIALOG_XML}" VERBATIM)
target_sources(prism_surface_protocol PRIVATE ${PRISM_DIALOG_HEADERS} "${PRISM_DIALOG_CODE}")

# The dialog protocol refers to xdg_toplevel. wlroots keeps its own protocol
# metadata private, so server and client targets share this generated copy.
set(PRISM_XDG_SHELL_XML "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml")
set(PRISM_XDG_SHELL_CODE "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell-v1.c")
add_custom_command(OUTPUT "${PRISM_XDG_SHELL_CODE}"
    COMMAND "${WAYLAND_SCANNER}" private-code "${PRISM_XDG_SHELL_XML}" "${PRISM_XDG_SHELL_CODE}"
    DEPENDS "${PRISM_XDG_SHELL_XML}" VERBATIM)
target_sources(prism_surface_protocol PRIVATE "${PRISM_XDG_SHELL_CODE}")

set(PRISM_FOREIGN_XML "${WAYLAND_PROTOCOLS_DIR}/unstable/xdg-foreign/xdg-foreign-unstable-v2.xml")
set(PRISM_FOREIGN_HEADERS
    "${CMAKE_CURRENT_BINARY_DIR}/xdg-foreign-unstable-v2-client.h"
    "${CMAKE_CURRENT_BINARY_DIR}/xdg-foreign-unstable-v2-server.h")
set(PRISM_FOREIGN_CODE "${CMAKE_CURRENT_BINARY_DIR}/xdg-foreign-unstable-v2.c")
add_custom_command(OUTPUT ${PRISM_FOREIGN_HEADERS} "${PRISM_FOREIGN_CODE}"
    COMMAND "${WAYLAND_SCANNER}" client-header "${PRISM_FOREIGN_XML}" "${CMAKE_CURRENT_BINARY_DIR}/xdg-foreign-unstable-v2-client.h"
    COMMAND "${WAYLAND_SCANNER}" server-header "${PRISM_FOREIGN_XML}" "${CMAKE_CURRENT_BINARY_DIR}/xdg-foreign-unstable-v2-server.h"
    COMMAND "${WAYLAND_SCANNER}" private-code "${PRISM_FOREIGN_XML}" "${PRISM_FOREIGN_CODE}"
    DEPENDS "${PRISM_FOREIGN_XML}" VERBATIM)
target_sources(prism_surface_protocol PRIVATE ${PRISM_FOREIGN_HEADERS} "${PRISM_FOREIGN_CODE}")

set(PRISM_LAYER_SHELL_XML "${CMAKE_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml")
set(PRISM_LAYER_SHELL_CLIENT_HEADER "${CMAKE_CURRENT_BINARY_DIR}/wlr-layer-shell-unstable-v1-client.h")
set(PRISM_LAYER_SHELL_CODE "${CMAKE_CURRENT_BINARY_DIR}/wlr-layer-shell-unstable-v1.c")
add_custom_command(OUTPUT "${PRISM_LAYER_SHELL_CLIENT_HEADER}" "${PRISM_LAYER_SHELL_CODE}"
    COMMAND "${WAYLAND_SCANNER}" client-header "${PRISM_LAYER_SHELL_XML}" "${PRISM_LAYER_SHELL_CLIENT_HEADER}"
    COMMAND "${WAYLAND_SCANNER}" private-code "${PRISM_LAYER_SHELL_XML}" "${PRISM_LAYER_SHELL_CODE}"
    DEPENDS "${PRISM_LAYER_SHELL_XML}" VERBATIM)
target_sources(prism_surface_protocol PRIVATE "${PRISM_LAYER_SHELL_CLIENT_HEADER}" "${PRISM_LAYER_SHELL_CODE}")

set(PRISM_WIN_DECO_XML "${CMAKE_SOURCE_DIR}/protocols/prism-window-decoration-v1.xml")
set(PRISM_WIN_DECO_HEADERS
    "${CMAKE_CURRENT_BINARY_DIR}/prism-window-decoration-v1-client.h"
    "${CMAKE_CURRENT_BINARY_DIR}/prism-window-decoration-v1-server.h")
set(PRISM_WIN_DECO_CODE "${CMAKE_CURRENT_BINARY_DIR}/prism-window-decoration-v1.c")
add_custom_command(OUTPUT ${PRISM_WIN_DECO_HEADERS} "${PRISM_WIN_DECO_CODE}"
    COMMAND "${WAYLAND_SCANNER}" client-header "${PRISM_WIN_DECO_XML}" "${CMAKE_CURRENT_BINARY_DIR}/prism-window-decoration-v1-client.h"
    COMMAND "${WAYLAND_SCANNER}" server-header "${PRISM_WIN_DECO_XML}" "${CMAKE_CURRENT_BINARY_DIR}/prism-window-decoration-v1-server.h"
    COMMAND "${WAYLAND_SCANNER}" private-code "${PRISM_WIN_DECO_XML}" "${PRISM_WIN_DECO_CODE}"
    DEPENDS "${PRISM_WIN_DECO_XML}" VERBATIM)
target_sources(prism_surface_protocol PRIVATE ${PRISM_WIN_DECO_HEADERS} "${PRISM_WIN_DECO_CODE}")

set(PRISM_ANCHOR_XML "${CMAKE_SOURCE_DIR}/protocols/prism-surface-anchors-v1.xml")
set(PRISM_ANCHOR_HEADERS
    "${CMAKE_CURRENT_BINARY_DIR}/prism-surface-anchors-v1-client.h"
    "${CMAKE_CURRENT_BINARY_DIR}/prism-surface-anchors-v1-server.h")
set(PRISM_ANCHOR_CODE "${CMAKE_CURRENT_BINARY_DIR}/prism-surface-anchors-v1.c")
add_custom_command(OUTPUT ${PRISM_ANCHOR_HEADERS} "${PRISM_ANCHOR_CODE}"
    COMMAND "${WAYLAND_SCANNER}" client-header "${PRISM_ANCHOR_XML}" "${CMAKE_CURRENT_BINARY_DIR}/prism-surface-anchors-v1-client.h"
    COMMAND "${WAYLAND_SCANNER}" server-header "${PRISM_ANCHOR_XML}" "${CMAKE_CURRENT_BINARY_DIR}/prism-surface-anchors-v1-server.h"
    COMMAND "${WAYLAND_SCANNER}" private-code "${PRISM_ANCHOR_XML}" "${PRISM_ANCHOR_CODE}"
    DEPENDS "${PRISM_ANCHOR_XML}" VERBATIM)
target_sources(prism_surface_protocol PRIVATE ${PRISM_ANCHOR_HEADERS} "${PRISM_ANCHOR_CODE}")
