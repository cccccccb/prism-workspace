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

## Recipe 4: Validate a New Lumen UI Before Deployment
1. Call `prism_read_guide(topic="lumen-dsl")` if unsure of syntax.
2. Call `prism_lumen_validate(source="<your .prism source>")`.
3. If `ok == false`, fix the exact `line` / `column` reported in `error.message` and re-run until `ok == true`.
