Operate Prism app '{{app_id}}' to achieve: {{goal}}
1. Call prism_get_overview() to check current desktop state.
2. Call prism_launch_app(app_id="{{app_id}}") and confirm verified=true.
3. Call prism_get_window_tree() to verify window geometry and focus.
4. Report observed evidence for every step.
