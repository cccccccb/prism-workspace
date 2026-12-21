Perform configuration change: {{setting_goal}}
1. Call prism_get_overview() and read result.daemon.agent_app_id.
2. Call prism_list_services() to confirm prism.settings is online.
3. Read the current value with prism_settings_get(key=...).
4. Apply the change with prism_settings_set(key=..., value_json=...) using valid JSON text (e.g. '"dark"' or '16'):
   - For app settings, write under app.<agent_app_id>.* (always allowed).
   - For system.* settings, prism-mcp must be launched with --allow-system-write.
5. Confirm verified == true and readback matches.
