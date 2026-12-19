# Lumen (.prism) Quick Reference

## Skeleton
```prism
app MyApp {
    state {
        title: string = "Hello"
        total: number = 0
        enabled: bool = true
    }
    actions {
        increment()
        set_title(text: string)
    }
    layout {
        Card(material: "window", padding: @window_padding, a11y.role: .window, a11y.label: "MyApp") {
            VStack(spacing: 12) {
                Text(state.title, font: 18, foreground: @text)
                InteractionTarget(action: actions.increment(), a11y.label: "Increment") {
                    Visual(height: 36, cornerRadius: 8, background: @controlTint) {
                        Text("Total: ${state.total}", font: 14, foreground: @text)
                    }
                }
            }
        }
    }
}
```

## Key Rules & Pitfalls
- **Presets**: `pub preset Name { ... on hovered { background: @hover } motion (background): "control.feedback" }`; import with `use ./ui/presets { Name }` and apply via `preset: Name`.
- **Transitions**: `background` / `opacity` / `scale` transitions apply to `Visual`; `foreground` applies to `Text`/`Icon`/`Progress`/`Toggle`.
- **Conditionals & Lists**: `if (cond) { ... }` and keyed loop `for item in state.items key item.id { ... }` (space before `key`, no colon).
- **Sliders**: Require 3 child `Visual` parts: `sliderPart: .track`, `sliderPart: .fill`, `sliderPart: .thumb`.
- **VideoSurface**: Zero-copy DMA-BUF surface (`VideoSurface(stream: state.stream_id, fit: .contain)`), never cached by Skia.
- **Validation**: Always run `prism_lumen_validate(source=...)` or `prism_lumen_validate(file_path=...)` to verify zero errors and inspect chunk/cache/slots/actions metrics.
- **Avoid Common Hallucinations**: Root UI block is `layout { ... }` (not `body`/`view`); numeric type is `number` (not `int`/`float`); do NOT name a `state` or `actions` field `count` (collides with generated C++ `LocalSlot::Count` sentinel); image assets use `asset("file.png")` without a duplicate `assets/` prefix; do NOT reference `@viewport.width` or `@viewport.height` (clients cannot read window dimensions — Wayland BSP compositor computes all window geometry; use `flex`, `overflow: .clip`, and `ScrollView`).
