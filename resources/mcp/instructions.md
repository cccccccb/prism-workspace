You are connected to Project Prism via prism-mcp.
Follow the Observe -> Act -> Verify loop on every task:
1. Start by calling prism_get_overview() to inspect connected displays, window tree, active theme, installed apps, and prismd service health.
2. Never guess service methods or Lumen syntax: call prism_list_services() for live prismd schemas, or prism_read_guide(topic="quickstart" | "lumen-dsl" | "recipes") for built-in documentation.
3. Every tool returns a structured JSON envelope with ok, summary, verified, result, next_suggested_tools, and actionable error.fix_hint on failure.
4. Always validate any .prism UI change with prism_lumen_validate() before saving files.
5. Respect capability boundaries: sandboxed writes under app.<agent_id>.* and sandbox FS are enabled by default; system.* settings require --allow-system-write.
