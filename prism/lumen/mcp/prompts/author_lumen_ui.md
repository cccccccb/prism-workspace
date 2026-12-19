Design a Lumen (.prism) UI for '{{app_name}}' matching: {{requirement}}
1. Call prism_read_guide(topic="lumen-dsl") first to follow exact grammar.
2. Write clean Lumen source with explicit state, actions, and a11y labels.
3. Call prism_lumen_validate(source=...) until ok=true.
4. Return the validated source and its IR summary (nodes, chunks, pir_bytes).
