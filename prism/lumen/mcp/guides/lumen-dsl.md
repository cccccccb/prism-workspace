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
- **Presets**: `pub preset Name { ... on hovered { background: @hover, cornerRadius: 12 } motion (background, cornerRadius): "control.feedback" }`; import with `use ./ui/presets { Name }` and apply via `preset: Name`.
- **Transitions & States**: `opacity` / `scale` / `translateX/Y` belong on `Visual`; `background` / `cornerRadius` / `borderWidth` / `borderColor` / `shadow*` state overrides and `motion(...)` work on any control that permits those properties; `foreground` applies to `Text`/`Icon`/`Progress`/`Toggle`. `Text` also supports native glyph-level `textMotion: .none | .numericRoll | .crossSlide` paired with `motion (text): "<token>"` (`.numericRoll` enables HarfBuzz `tnum` tabular numerals and rolls only changed digits with zero extra nodes).
- **Lifecycle Motion (`enter` / `exit`) & Remount `key:`**: `preset` and `Visual` support `enter { opacity: 0, translateY: 12, motion: "popup.open" }` and `exit { opacity: 0, scale: 0.96, motion: "popup.close" }` for mount/unmount visual transform transitions (only `VisualOnlyTransform && Animatable` properties + optional `motion: "<token>"`, falling back to property `motion(...)`). Non-choice elements support `key: <expr>` (e.g. `Visual(preset: ClockDigitRoll, key: glyph)`) to trigger exit+enter when identity changes. Do NOT wrap interactive controls (`InteractionTarget`, etc.) inside `Visual`.
- **Content-Hugging & Bounds**: Containers default to stretching in stacks unless `width`/`height` or `fitWidth: true` / `fitHeight: true` is set; clamp with `minWidth`, `maxWidth`, `minHeight`, `maxHeight`.
- **Events**: `action` (click), `onEdit` (live text edit), `onChange` (slider preview), `onCommit` (slider release / `TextField` Enter), `onHover` (`onHoverEnter`), and `onHoverLeave` are independent event channels and can be combined on the same control.
- **Overlays (`Popup` / `Menu` / `Tooltip`)**: Anchor with `for: anchor_id`, control placement via `placement` (`.auto`|`.below`|`.above`|`.left`|`.right`|`.center`|`.atCursor`), `anchorAlign` (`.start`|`.center`|`.end`), `gap`, `arrow` (`.none`|`.notch`), `dismissPolicy` (`.lightDismiss`|`.escapeOnly`|`.manual`), and `backdrop` (`.none`|`.dim`|`.blur`).
- **Expressions & Pure Builtins**: Supports `+ - * / %`, comparisons, `&& || !`, ternary `cond ? a : b`, string interpolation `"${expr}"`, and 11 pure builtins: `min`, `max`, `clamp`, `abs`, `round`, `floor`, `ceil`, `len`, `empty`, `format(val[, digits])`, `alpha(color, opacity)`.
- **Conditionals & Lists**: `if (cond) { ... }` and keyed loop `for item in state.items key <expr> { ... }` (space before `key`, no colon; `key <expr>` evaluates any `number` or `string` expression).
- **Sliders**: Require 3 child `Visual` parts: `sliderPart: .track`, `sliderPart: .fill`, `sliderPart: .thumb`.
- **VideoSurface**: Zero-copy DMA-BUF surface (`VideoSurface(stream: state.stream_id, fit: .contain)`), never cached by Skia.
- **Validation**: Always run `prism_lumen_validate(source=...)` or `prism_lumen_validate(file_path=...)` to verify zero errors and inspect chunk/cache/slots/actions metrics.
- **Avoid Common Hallucinations**: Root UI block is `layout { ... }` (not `body`/`view`); numeric type is `number` (not `int`/`float`); do NOT name a `state` or `actions` field `count` (collides with generated C++ `LocalSlot::Count` sentinel); image assets use `asset("file.png")` without a duplicate `assets/` prefix; do NOT reference `@viewport.width` or `@viewport.height` (clients cannot read window dimensions — Wayland BSP compositor computes all window geometry; use `flex`, `overflow: .clip`, and `ScrollView`).
