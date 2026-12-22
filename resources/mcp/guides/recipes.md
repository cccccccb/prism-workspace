# Prism MCP Standard Recipes

## Recipe 1: Health Check & Desktop Inventory
1. Call `prism_get_overview()`.
2. Confirm `wm.connected == true` and `daemon.connected == true`.
3. Call `prism_system_info()` to inspect CPU cores, memory, and uptime.

## Recipe 2: Launch & Tile Two Apps
1. Call `prism_launch_app(app_id="prism_notepad")` -> confirm `verified: true`.
2. Call `prism_launch_app(app_id="demo_settings")` -> confirm `verified: true`.
3. Call `prism_window_control(op="layout", value="splith")`.
4. Call `prism_get_window_tree()` to verify both views and their tile rectangles.

## Recipe 3: Persist & Verify Sandboxed App Data
1. Call `prism_settings_set(key="app.prism.mcp.agent.theme_note", value_json="\"dark-verified\"")`.
2. Call `prism_fs_write(path="notes/hello.txt", content="Hello from MCP")`.
3. Call `prism_fs_read(path="notes/hello.txt")` to confirm content round-trip.

## Recipe 4: Inspect & Operate Inside a Running App (Observe -> Act -> Verify)
1. Call `prism_launch_app(app_id="prism_notepad")` -> record `instance_id` and confirm `verified: true`.
2. Call `prism_inspect_app_ui(instance_id=<id>)` -> read `result.actions`, `result.slots`, and `result.semantic_nodes`.
3. Call `prism_invoke_app_action(instance_id=<id>, action="new_doc", args=[])` -> confirm `ok: true`, `verified: true`, and `state_changed: true` (or updated `snapshot.slots`).
4. Close the focused window when done via `prism_window_control(op="close")`.

## Recipe 5: Validate, Hot-Reload & Visually Verify a Lumen UI
1. Call `prism_read_guide(topic="lumen-dsl")` if unsure of syntax.
2. Call `prism_lumen_validate(source="<your .prism source>")` (or `file_path=...`) until `ok == true`.
3. Call `prism_lumen_hot_reload(instance_id=<id>, source="...")` (or `file_path=...`) -> confirm `reloaded: true`, `after_ir_generation > before_ir_generation`, and preserved live `state_revision`.
4. Call `prism_capture_screenshot(max_width=1280)` to visually verify layout, contrast, and text rendering on the live desktop.

## Recipe 6: Open or Save a File Through the System File Chooser
1. Trigger the app's open/save action via `prism_invoke_app_action(instance_id=<id>, action="open_panel", args=[])` (or `"save_as"`).
2. Confirm the system modal `prism.file_chooser` is mapped via `prism_get_overview()` or `prism_capture_screenshot()`.
3. Drive the file chooser with `prism_input_keyboard(op="key", key="Down")` / `key="Return"` (or `key="Escape"` to cancel).
4. Verify the app updated its document state via `prism_inspect_app_ui(instance_id=<id>)`.

## Recipe 7: Send Desktop Notifications & Drive System Modal Dialogs
1. Send a non-focus-stealing notification: `prism_notify_send(title="Task Complete", message="Exported 12 files.", tone="success", timeout_ms=4000)`.
2. Dismiss it early if needed: `prism_notify_close(notification_id=<id>)`.
3. When an app opens a `prism.dialog` system modal (e.g. closing a dirty Notepad tab), confirm `prism.dialog` in `prism_get_overview()` or `prism_capture_screenshot()`, then press `Escape` / `Return` via `prism_input_keyboard` or click buttons via `prism_input_pointer`.
