# Prism MCP Quickstart Guide

## What is Project Prism?
Project Prism is a lightweight C++20 Wayland desktop (wlroots-0.18 + Skia Ganesh GLES) built around:
- **prism-wm**: Tiling Wayland compositor with 4 layers (Desktop, TopBar, Dock, AppGroup) and IPC control.
- **prism-launcher**: Prewarmed app host pool and lifecycle controller (manages app launch & themes).
- **prismd**: Out-of-process OS service daemon over UDS with Broker capability enforcement, SQLite WAL storage, and portal services (`prism.file_chooser`, `prism.dialog`, `prism.notify`, `prism.fonts`).
- **prism-portal**: Single resident trusted Wayland UI daemon rendering system file choosers, modal dialogs, desktop notification stacks, and window toasts.
- **Lumen (.prism -> .pir)**: Declarative UI language compiled by `prismc` into zero-parse Typed UI IR.

## Recommended First 3 Commands
1. `prism_get_overview()` -> Full snapshot of displays, windows, theme, apps, and `prismd` status.
2. `prism_list_services()` -> Live catalog of all backend services, method IDs, JSON schemas, and risk levels.
3. `prism_launch_app(app_id="prism_notepad")` -> Launch an app and verify `FirstPresented`.

## Core Tool Map
- **Observe**: `prism_get_overview` (outputs, tree, WM status/FPS, running inspectable apps, theme, prismd), `prism_get_window_tree`, `prism_capture_screenshot` (live PNG frame), `prism_list_services`, `prism_system_info`, `prism_read_guide`
- **Desktop**: `prism_launch_app`, `prism_window_control` (focus/swap/workspace/move_workspace/layout/fullscreen/close/get_theme/set_theme/set_color_scheme; supports targeted `node_id`/`instance_id`/`app_id`)
- **Input & Clipboard**: `prism_input_pointer` (move/click/double_click/down/up/scroll), `prism_input_keyboard` (type_text/key/shortcut), `prism_clipboard_get`, `prism_clipboard_set`
- **App UI & Actions**: `prism_inspect_app_ui` (live semantic tree, state slots, callable actions), `prism_invoke_app_action` (invoke typed action + readback), `prism_lumen_hot_reload` (live UI reload preserving StateStore)
- **Settings (SQLite WAL)**: `prism_settings_get`, `prism_settings_set`
- **Sandboxed Files**: `prism_fs_list`, `prism_fs_read`, `prism_fs_write`
- **Desktop Notifications**: `prism_notify_send`, `prism_notify_close`
- **Lumen UI Compiler**: `prism_lumen_validate` (compile check + slots/actions contract summary)
- **Generic Bus**: `prism_call_service` (invoke any `prismd` service/method from `prism_list_services`)

## Result Contract
Every tool returns:
- `ok`: boolean success flag
- `verified`: whether post-state was read back / confirmed
- `summary`: concise human-readable outcome
- `result`: typed structured data
- `next_suggested_tools`: recommended follow-up calls
- `error`: `{ code, message, recoverable, fix_hint }` when `ok == false`
