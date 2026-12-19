Operate Prism app '{{app_id}}' to achieve: {{goal}}
1. Call prism_get_overview() to check current desktop state.
2. Call prism_launch_app(app_id="{{app_id}}") and confirm verified=true (note instance_id).
3. Call prism_inspect_app_ui(instance_id=...) to discover live state slots, semantic nodes, and exact actions.
4. Use prism_invoke_app_action(...) to perform the requested action and verify post-action state.
5. Call prism_get_window_tree() if window geometry/focus matters, and report observed evidence for every step.
