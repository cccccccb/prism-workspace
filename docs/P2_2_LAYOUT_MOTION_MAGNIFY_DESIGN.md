# P2-2 Design: Layout-Property Animation & Declarative Axis Magnification (`magnify`)

## 1. Background & Problem Statement

Stress-testing Prism's P1-2 animation engine and P2-1 rendering/icon stack with a macOS-grade Dock magnification wave exposed two foundational OS/UI-runtime gaps:

1. **No Layout-Property Animation Support**:
   - Layout-affecting scalar properties (`width`, `height`, `spacing`, `paddingX`, `paddingY`) are excluded from `PropFlags::Animatable` in `prism/include/prism/ui/ui_prop_schema.hpp`.
   - `Scene::AdvanceAnimations` only invalidates `Dirty::Paint`, and `FrameBuildWorkflow` applies animated presentation values *after* `LayoutWork` completes.
   - As a result, animated layout expansion (e.g., a `fitWidth: true` glass capsule expanding smoothly to accommodate magnified children, or `DockPanelPageBtnSurface` animating `width`) cannot update layout bounds, Wayland `SurfaceEffectRegion` (Dual-Kawase frosted glass), or `wl_surface` input geometry in lockstep.

2. **No Continuous Axis Proximity / Magnification Primitive**:
   - `Scene` input currently exposes only discrete single-node `hovered` state and discrete `onHover` / `onHoverLeave` events.
   - Implementing a Dock wave inside an app's C++ business module (`dock.so`) via discrete hover callbacks suffers from four structural defects:
     - Crossing inter-icon `spacing` gaps fires spurious `HoverLeave` collapses.
     - High-frequency pointer motion (125–1000 Hz) thrashes C-ABI state updates and full list diffs.
     - UI presentation geometry leaks into business model structs (`DockAppEntry`).
     - Dynamic bounds shifts under a stationary cursor cause hit-test feedback oscillation.

## 2. Design Principles

- **OS-Native Generality**: Both capabilities belong in Prism's core Lumen compiler, PIR contract, and `Scene` runtime—not in `prism-dock` workarounds. Any `HStack` or `VStack` across the OS (Dock, Workspaces strip, App bars, Media controls) can opt in declaratively.
- **Zero Business-Layer Pollution**: `prism-dock/src/*` remains pure application/shell state; it knows nothing about cursor coordinates, wave falloff, or frame-by-frame slot widths.
- **Compositor & Glass Lockstep**: Animated layout changes mark `Dirty::Layout | Dirty::Paint | Dirty::Composite` only while active, keeping `prism-wm` Dual-Kawase backdrop regions and rounded corners undistorted at 60 fps and preserving zero overhead when idle.
- **Pre-Release Single Contract**: No PIR/SDK/ABI version bumps; update lexer, parser, lowerer, PIR codec, blueprint builder, runtime, and motion packs atomically.

---

## 3. Architecture

### 3.1 Building Block 1: Layout-Property Animation (`prism/ui` + `prism/runtime`)

1. **Schema Enablement (`prism/include/prism/ui/ui_prop_schema.hpp`)**:
   - Mark `Width`, `Height`, `Spacing`, `PaddingX`, `PaddingY` with `PropFlags::Animatable` and `InterpolatorKind::Scalar` (retaining `DirtyFlags::Layout`).
   - Add a helper `bool IsLayoutDirtyProperty(DslProperty)` (checking `HasFlag(ui::MetaOf(prop).dirty, ui::DirtyFlags::Layout)`).

2. **Snapshot Capture Before Layout (`prism/runtime/scene_popup_surface.cpp`)**:
   - In `Scene::CaptureSnapshotNode(index, mode)`: when `mode == SnapshotMode::ForLayout` and `animation_state_` has active tracks on the node whose property has `DirtyFlags::Layout`, apply those tracks' `presented` values into `item.style` *before* `LayoutWork` runs.

3. **Targeted Dirty Propagation (`prism/runtime/scene_animation.cpp`, `scene.cpp`)**:
   - In `Scene::RetargetPresentation`: when a layout-affecting property starts/retargets an animation track, invalidate `Dirty::Layout | Dirty::Paint | Dirty::Composite` and set `input_dirty_ = true`.
   - In `Scene::AdvanceAnimations`: accumulate `bool layout_changed`. When any layout-affecting track changes `presented` (or completes/cancels), invalidate `Dirty::Layout | Dirty::Paint | Dirty::Composite` and set `input_dirty_ = true`. When only paint tracks advance, keep the existing `Dirty::Paint`-only fast path.

---

### 3.2 Building Block 2: Declarative Axis Magnification (`magnify { ... }`)

#### 3.2.1 Lumen Syntax & Semantics

Add a first-class lexer keyword `Keyword::Magnify` (`magnify`) allowed inside `HStack` and `VStack` element bodies (validated at compile time during lowering; rejected on non-stack kinds):

```prism
HStack(fitWidth: true, height: @dock_slot_height, align: .center,
       spacing: @dock_spacing) {
    magnify {
        scale: 1.50
        lift: 10
        radius: 108
        motion: "control.magnify"
    }
    ...
}
```

Contract fields (`MagnifySpec` / `MagnifyDesc`):
- `scale` (`number`, default `1.0`, range `[1.0, 2.5]`): Peak main/cross magnification factor at distance `0`.
- `lift` (`number`, default `0.0`, range `[-64.0, 64.0]`): Peak cross-axis lift in logical px (for `HStack`: negative `translateY` = upward lift; for `VStack`: negative `translateX` = leftward lift; negative values invert direction).
- `radius` (`number`, default `120.0`, range `[16.0, 512.0]`): Half-width of the raised-cosine influence bell in rest-space logical px.
- `motion` (`string`, required): Named transition in the active `MotionPack` driving spring engagement/release (e.g., `"control.magnify"`). No app-specific default exists in compiler or runtime; omitting `motion` is a compile-time error.

#### 3.2.2 IR, PIR Codec, and Blueprint Plumbing

- **AST (`prism/lumen/lumen_ast.hpp`)**: `MagnifyAst` attached as `std::optional<MagnifyAst> magnify` on `ElementNode`.
- **IR (`prism/include/prism/ir/compiled_package_ir.hpp`)**: `MagnifyDesc { bool enabled; double scale; double lift; double radius; StringSlice motion_name; }` on `NodeDesc`.
- **PIR Codec (`prism/lumen/pir_codec.cpp`)**: Binary read/write of `MagnifyDesc` alongside `LifecyclePoseDesc`.
- **Blueprint & Runtime (`prism/include/prism/runtime/magnify_spec.hpp`, `blueprint.hpp`, `scene.hpp`)**: `MagnifySpec` stored on `NodeDescriptor` (zero cost on nodes without `magnify`).

#### 3.2.3 Runtime Wave Physics & Anti-Oscillation Model (`prism/runtime/scene_magnify.cpp`)

Each active magnifying stack node owns a lightweight `MagnifyState` inside `Scene::AnimationState`:
- `engagement` (`animation::MotionController`): Spring-driven envelope `0.0` (rest) ↔ `1.0` (engaged) using `ResolveMotion(spec.motion, theme_)`. Automatically obeys `reduced_motion` (when reduced motion is active, wave is disabled and remains at rest `0.0`).
- `axis_pos` (`animation::MotionController`): Fast critically-damped follow derived proportionally (`clamp(response_ms * 0.30, 35, 90) ms`) from the resolved `motion` pack transition, eliminating micro-jitter when sweeping rapidly across items without hardcoded runtime curves.
- `engaged` (`bool`): True whenever any active pointer inside the viewport falls within the magnifying container's **live expanded bounds** (extended vertically upward by `lift + max_scale_overflow` while already engaged, so hovering onto the lifted upper edge of a magnified icon never drops engagement!).

**Oscillation-Free Rest-Space Mapping**:
- For each visible, non-floating child `i` of the magnifying stack:
  - Its rest main-axis length is `r_i = rest_main(child_i)` (from authored size or unmagnified measured size).
  - Non-magnifiable dividers (`child.kind == Kind::Separator || r_i <= 4.0`) always receive `weight = 0.0`, `scale = 1.0`, `lift = 0.0`—they smoothly glide horizontally with neighboring groups without distorting.
- Given pointer coordinate `p` along the stack's main axis and each child's last resolved layout interval `[x_i, x_i + w_i]`:
  - Map `p` monotonically into rest space `u` by piecewise-linear inverse interpolation over the current child intervals and gaps:
    - Inside child `i`: `u = rest_start_i + clamp((p - x_i) / w_i, 0, 1) * r_i`.
    - Inside gap `(i, i+1)`: `u = rest_end_i + clamp((p - (x_i + w_i)) / gap_i, 0, 1) * spacing`.
  - This guarantees that centering the cursor on icon `i` always maps to icon `i`'s exact rest center `c_i`, moving across `spacing` gaps is continuous with zero collapse, and fixed-point convergence is guaranteed with zero oscillation.

**Wave Kernel & Exact Slot-to-Visual Geometry**:
- Raised-cosine (Hann) kernel with compact support:
  $$w_i = \begin{cases} 0.5 \cdot \left(1 + \cos\left(\frac{\pi \cdot |c_i - u|}{\text{radius}}\right)\right) & |c_i - u| < \text{radius} \\ 0 & |c_i - u| \ge \text{radius} \end{cases}$$
- Let `e_layout = std::max(0.0, engagement)` (never compresses layout below rest width) and `e_visual = std::clamp(engagement, -0.06, 1.15)` (allows subtle physical settle on spring rebound):
  - **Layout slot scale**: `slot_scale_i = 1.0 + (spec.scale - 1.0) * w_i * e_layout`
  - **Visual scale**: `vis_scale_i = 1.0 + (spec.scale - 1.0) * w_i * e_visual`
  - **Cross-axis lift**: `lift_i = spec.lift * w_i * e_visual`
- **Layout integration (`layout_engine.cpp` & `control_registry.cpp`)**:
  - `SnapshotNode` carries `double axis_magnify_scale{1.0};`.
  - `MeasureStep` multiplies the child's main-axis contribution by `axis_magnify_scale`; `LayoutFlowChildren` multiplies `base_length` by `axis_magnify_scale`.
  - Inside each expanded `InteractionTarget` slot (`align: .center`), its fixed-size child `VStack` remains centered at rest width `r_i`.
- **Presentation integration (`scene_popup_surface.cpp` / `scene_animation.cpp`)**:
  - Each magnified child receives `presentation_scope_override = true` with `scale_x *= vis_scale_i`, `scale_y *= vis_scale_i`, `translate_y -= lift_i` (for `HStack`), anchored at `(origin_x = 0.5, origin_y = 1.0)`.
  - Because `VStack` of width `r_i` is centered inside a slot of width `r_i * slot_scale_i` and scaled around `origin_x = 0.5` by `vis_scale_i`, the magnified squircle fills `[0, r_i * slot_scale_i]` edge-to-edge while preserving exact `@dock_spacing` between adjacent icons.
  - Because `SkCanvas::getTotalMatrix()` includes `vis_scale_i`, P2-1's `lunasvg` vector codec automatically selects crisp higher physical pixel buckets (`20 -> 24 -> 32`).

---

### 3.3 Building Block 3: Dock & Motion Pack Integration

1. **Motion Packs (`resources/motions/{prism,subtle,instant}/motion.prism`)**:
   - `prism`: `D.Spring("magnify", responseMs: 185, dampingRatio: 0.78)` + `D.Transition("control.magnify", timing: "magnify")`.
   - `subtle`: `D.Spring("magnify", responseMs: 160, dampingRatio: 0.96)`.
   - `instant`: `D.Timing("magnify", durationMs: 0, easing: "linear")`.

2. **Prism Dock (`prism-dock/ui/dock.prism`, `prism-dock/ui/presets.prism`)**:
   - Center App Capsule `HStack` declares `magnify { scale: 1.50, lift: 10, radius: 108, motion: "control.magnify" }`.
   - Each Center Capsule app `InteractionTarget` adds `align: .center, justify: .end` so its inner `VStack` stays cleanly centered horizontally and anchored to the bottom of the expanding slot.
   - Remove redundant discrete `on hovered { scale: 1.10 translateY: -2.5 }` from `DockAppSquircle` (retain tactile `on pressed { scale: 0.92 translateY: 1.5 }`) so hover motion is 100% driven by the continuous wave without double-jumping.
   - Left and Right capsules remain fixed-size and glide smoothly outward/inward as the Center Capsule expands/contracts inside `HStack(anchor: .center)`.
   - Vertical headroom verification: `40 * (1.50 - 1.0) + 10 = 30 px < 36 px` available transparent top headroom inside the existing `96 px` Wayland layer surface (`shell_bottom_height(72) + shell_bottom_shadow_bleed(24)`), requiring zero Wayland surface resizes.

---

## 4. Verification Plan

1. **Dual-Arch Clean Builds**: WSL x86_64 and ARM64 (`-j4`), 0 errors / 0 warnings.
2. **Code Style & Limits**: `python3 tools/check-code-style.py` passes (all owned C/C++ files <= 800 lines, `clang-format-19`, no `goto`, no long lambdas).
3. **Regression Tests**: `ctest -R "lumen|abi"` 3/3 pass without modifying `tests/`.
4. **Live Hardware Verification (`m@192.168.137.109` physical `HDMI-A-3`)**:
   - Deploy updated `prism-app-host`, `prism-dock`, and motion packs.
   - Sweep pointer across Dock Center Capsule icons and out of Dock; verify via live captures:
     - Smooth parabolic scale & vertical lift gradient across adjacent icons with zero overlap and crisp `lunasvg` rendering.
     - Center Capsule Dual-Kawase glass smoothly expands/contracts in lockstep; Left & Right capsules glide symmetrically outward/inward.
     - Crossing inter-icon gaps causes zero collapse/flicker.
     - Leaving Dock smoothly springs back to exact rest geometry with zero clipped shadow or residue.
