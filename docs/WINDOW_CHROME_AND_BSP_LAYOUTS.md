# Window Chrome, Minimize/Fullscreen Lifecycle & BSP Layout Switcher Design

> Status: Approved for Phased Implementation (Stages C1–C4)  
> Scope: OS-level SSD Window Chrome, Minimize/Fullscreen/Close controls (no Maximize), data-driven Windows-Snap-style BSP Layout Switcher, Interactive Empty-Slot Snap Assist, Dock Minimize/Restore Loop & Compositor Anchor Hooks for Upcoming Curve + Custom Shader Transitions.

---

## 1. Design Principles & OS Responsibility Layering

Project Prism treats window chrome, tiling topology, and window lifecycle as **Operating System responsibilities**, never application boilerplate:

1. **Zero App Boilerplate & Universal Wayland Compatibility**:
   - Native Lumen apps (`prism_notepad`, `demo_settings`, `demo_player`) and third-party XDG Wayland clients receive uniform window controls automatically via server-side decoration (`xdg-decoration-unstable-v1`).
   - Apps never implement close/minimize/fullscreen buttons or BSP layout popovers inside `.prism` files.
2. **Strict Separation Between Compositor Kernel and Lumen/Skia Decoration Service (Scheme A)**:
   - **`prism-wm` (Pure Compositor Kernel & `TreeEngine` — ZERO UI drawing, ZERO font/icon loading)**:
     - Authoritative owner of window lifecycle (`Normal`, `Minimized`, `Fullscreen`), BSP tree topology, interactive `SlotPlaceholder` nodes, `xdg-decoration-unstable-v1` (`SERVER_SIDE` default), and Dock Icon Anchor rects (`node_id -> LogicalRect`).
     - Reserves `window_header_height` (`28px`, from `ThemeSnapshot`) at the top of each non-fullscreen, non-dialog tiled window (`view->xdg_tree` placed at `(0, 28)` inside `view->scene_tree`), and merges `SurfaceEffects` into a single unified Dual-Kawase backdrop blur covering the entire tile.
     - Exposes a privileged Wayland extension **`prism_window_decoration_v1`** (gated in `FilterGlobal` to clients holding `wm.layer_surface`) allowing the external decoration service to mount standard `wl_surface`s directly inside each `WlrXdgView`'s `scene_tree` at `(0, 0)`.
     - Guarantees **100% atomic Z-order** (dialogs properly occlude chrome), **zero cross-process frame drift** during 60fps drag/Overview/workspace-slide, **native Wayland pointer delivery**, and **single-texture GPU capture** by `SurfaceProjection` for next-phase macOS-curve + custom GLSL shader transitions.
     - Handles `prism_window_decoration_v1.start_move(serial)` to execute native BSP Drag-to-Swap / Drag-to-Split with `overlay_tree_` live drop-zone previews.
   - **`prism-chrome` (Independent Lumen + Skia OS Decoration & Overlay Service)**:
     - Authored 100% in **Lumen `.prism` DSL**, rendered by **Skia**, styled by `theme.prism` / `motion.prism`, using **`prism.fonts`** for full CJK/font-family fallback, **`IconRegistry`** for standard theme icons, and Prism's **property-driven animation system** for hover/leave transitions and future extensions!
     - Mounts one lightweight `W × 28px` Skia-rendered `wl_surface` per visible tiled window via `prism_window_decoration_v1` (serving both Prism Lumen apps AND arbitrary third-party Wayland apps, and remaining 60fps responsive even if an app freezes).
     - Also owns a transparent click-through `plane: "overlay"` surface (`0` input rects and `0` blur cost when idle) rendering:
       1. **BSP Layout Switcher Popover** opened directly in-process with 0ms latency under the hovered/clicked `[⊞]` orb, populated from external data-driven `resources/wm/layout_templates.json`, with per-slot hover highlight, live desktop ghost preview, and quick `Flip Axis` / `Equalize` controls.
       2. **Fullscreen Top-Edge Control Strip** revealed when the pointer touches the top screen edge (`y <= 2px`) in fullscreen mode, enabling pure mouse-only fullscreen exit and close.
   - **`prism-desktop` (Background Canvas on `plane: "background"`)**:
     - Renders **Interactive Empty-Slot Snap Assist Cards** at the exact `tile_bounds` of `InteractiveEmpty` `SlotPlaceholder` nodes on the active workspace (physically sitting behind tiled windows with direct click-through when unoccupied).
     - Offers one-click fill from minimized windows in the current workspace or installed apps, plus a top-right `×` collapse button.
     - Retains workspaces containing only minimized windows in Overview as non-empty.
   - **`prism-dock` (Bottom Workspace & Active Apps Dock)**:
     - Renders both active tiled windows and `minimized` windows in the Mid-Right Active Apps capsule with distinct visual state (`~55%` opacity + hollow/dashed indicator ring when minimized).
     - Click-focused → minimize; click-minimized → restore & focus; click-unfocused → focus.
     - Reports screen-space icon anchor rects (`LogicalRect`) to `prism-wm` for upcoming minimize/restore curve + shader animations.

---

## 2. Visual Specification: 28px Integrated Optical Glass Header & Personalized Controls

### 2.1 Geometry & Spacing
Every non-fullscreen, non-dialog XDG toplevel window occupies its full BSP `tile_bounds` `(x, y, w, h)`:
- **Unified Backdrop & Border**: `SurfaceEffects` renders one single Dual-Kawase backdrop blur, `window_radius` (`12px`), `1px` border / focus rim, and drop shadow around the entire `(x, y, w, h)` tile.
- **Top `28px` SSD Header (`WindowChrome`)**:
  - Top-left and top-right corners rounded to `@window_radius`; bottom edge meets client surface cleanly at `y = 28` with a `1px` `@windowHeaderBorder` hairline.
  - Client `xdg_toplevel` is positioned at `(0, 28)` inside `view->scene_tree` and configured to `(w, max(1, h - 28))`.
  - When `zxdg_toplevel_decoration_v1` configures `SERVER_SIDE`, client windows align seamlessly at `y = 28`.
- **Horizontal Layout & Balanced Spacing**:
  - **Left zone** (`padding_x = 10px`):
    - `14×14px` crisp app icon (resolved from installed icon theme PNGs with clean geometric fallback) + `8px` gap + anti-aliased `FreeType2` window title (`12px`, cleanly ellipsized with `16px` safety margin before buttons).
  - **Center blank zone**:
    - Natural drag handle for **Drag-to-Swap / Drag-to-Split** (`TreeEngine::MoveNodeRelative` with `hud_tree_` drop-zone indicator).
    - No Maximize action (single-click focuses; double-click does not maximize).
  - **Right zone** (`padding_x = 10px`):
    - 4 personalized macOS-inspired **Prism Optical Gem Orbs** (strictly **no Maximize button**):
      `[⊞ Layout]` `── 14px group gap ──` `[— Minimize]` `9px` `[⤢ Fullscreen]` `9px` `[× Close]`
    - Each orb: `13px` visual diameter with generous `22×28px` hit target (`>= 9px` visual gap between adjacent orbs so spacing feels airy and prevents misclicks).

### 2.2 macOS-Inspired Optical Gem Hover / Leave Icon Reveal
Instead of plain flat Windows wireframe icons:
- **Focused Window — Rest State (pointer outside control cluster)**:
  - Each control renders as a refined translucent optical glass orb with a subtle `1px` top-left specular rim and **no visible internal glyph** (`glyph_alpha = 0.0`):
    - Layout: `@chromeOrbLayout` (Prism Ice-Blue)
    - Minimize: `@chromeOrbMinimize` (Warm Amber)
    - Fullscreen: `@chromeOrbFullscreen` (Emerald Mint)
    - Close: `@chromeOrbClose` (Coral Rose)
- **Unfocused Window — Rest State**:
  - All 4 orbs soften to calm frosted pearls (`@chromeOrbInactive`), keeping multi-pane BSP workspaces serene.
- **Pointer Enter Control Cluster (Group Hover)**:
  - Smooth `highlight.fade` (`140ms cubic-bezier(0.2, 0.0, 0.0, 1.0)`) transition elevates `glyph_alpha: 0.0 -> 1.0` and brightens the orbs to their hover hues, smoothly revealing crisp anti-aliased etched micro-glyphs (`⊞`, `—`, `⤢`, `×`) inside each orb.
  - The specifically hovered orb receives an extra specular rim boost; hovering `[⊞]` for `280ms` (or clicking it immediately) opens the BSP Layout Switcher Popover.
- **Pointer Leave Control Cluster**:
  - Smoothly fades `glyph_alpha: 1.0 -> 0.0` over `140ms`, returning the buttons to clean jewel-like orbs.

---

## 3. Data-Driven BSP Layout Switcher (`resources/wm/layout_templates.json`)

All BSP layout templates are defined externally in `resources/wm/layout_templates.json` and loaded through shared `prism_contracts::LoadLayoutTemplateCatalog()` by both `prism-wm` and `prism-chrome` (single source of truth).

### 3.1 Built-in 8 Templates (2×4 Matrix)
1. `split_50_50` — 2-split: Left 50% / Right 50%
2. `split_65_35` — 2-split: Master Left 65% / Right 35%
3. `stack_50_50` — 2-split: Top 50% / Bottom 50%
4. `master_stack_3` — 3-split: Left 58% / Right-Top 50% / Right-Bottom 50%
5. `columns_3` — 3-split: 3 equal columns (33.3% × 3)
6. `focus_center_3` — 3-split: Left 25% / Center 50% / Right 25%
7. `grid_2x2` — 4-split: 2×2 equal grid
8. `master_stack_4` — 4-split: Left 55% / Right 3 equal rows

Footer micro-actions: `Flip Axis (⇄)` and `Equalize (⊞)`.

### 3.2 Slot-Targeted Placement Semantics (`ApplyLayoutTemplate`)
When the user clicks slot `slot_index` of `template_id` from source window `source_node_id`:
1. **Exact match (`N == slots`)**: Rebuilds the active workspace BSP tree to match `template_id`, places `source_node_id` in `slot_index`, and fills remaining slots with the other active windows in deterministic spatial order.
2. **Overflow (`N > slots`)**: Places `source_node_id` in `slot_index`, fills the next `slots - 2` slots with sibling windows, and places all remaining overflow windows cleanly inside an auto-equalized BSP sub-container in the final slot (no window is ever lost or hidden).
3. **Underflow (`N < slots`)**: Places `source_node_id` in `slot_index` and fills occupied slots; remaining unoccupied slots become persistent **`InteractiveEmpty` `SlotPlaceholder`** nodes (`expires_ns = 0`).
   - `prism-desktop` immediately displays frosted Snap Assist cards in those empty slots.
   - Any newly launched app on the active workspace automatically claims the first `InteractiveEmpty` slot (or a specific `target_slot_id` when launched from that slot's card).
   - Clicking `×` on an empty slot sends `DismissPlaceholder` to collapse it cleanly.

---

## 4. Minimize & Fullscreen Lifecycle (Shader Animation Ready)

### 4.1 Minimize Semantics in BSP
- `TreeEngine::MinimizeWindow(win)`:
  - Records a `MinimizedWindowEntry` on the owning `WorkspaceNode` capturing: `window`, stable `node_id`, and `RestoreAnchor` (previous sibling `node_id`, parent container `LayoutMode`, child side/fraction, or `slot_id`).
  - Detaches the `ViewNode` from the active BSP container and normalizes remaining sibling fractions so active tiles smoothly reflow (`SurfaceGeometry`).
  - `LayoutSnapshot` includes minimized views with `minimized = true`, `visible = false`, `workspace = ws.id`.
- `TreeEngine::RestoreWindow(node_id, target_slot_id)`:
  - Removes entry from `WorkspaceNode::minimized_views_`.
  - If `target_slot_id != 0`, binds directly into that placeholder slot; else if `anchor.sibling_node_id` still exists in the workspace, splits alongside it using the saved direction/ratio; else inserts via workspace auto-BSP policy.
  - Restores focus to the unminimized window.

### 4.2 Fullscreen Semantics (No Maximize)
- `xdg_toplevel::request_maximize` never creates a floating/overlapping maximized state (BSP tiles remain authoritative).
- `SetXdgFullscreen(view, enabled)`:
  - Hides `TOP` layer surfaces and disables `WindowChrome` (`header_height = 0`) so the client owns 100% of the physical output.
  - Pointer moving to top edge (`y <= 2px`) sets `LayoutSnapshot::fullscreen_bar_visible = true`; leaving `y > 56px` clears it.

### 4.3 Compositor Anchor Hook for Next-Phase Curve + Shader Animations
- `WorkspaceCommandOp::SetWindowAnchor` allows `prism-dock` to report each active window icon's exact screen-space `LogicalRect` to `WlrServer::dock_anchors_`.
- Combined with `view->scene_tree` wrapping both `WindowChrome` and `xdg_tree`, the upcoming animation phase can directly sample `SurfaceProjection` + `dock_anchors_[node_id]` in a vertex/fragment GLSL shader without modifying apps, Dock, or layout contracts.

---

## 5. Phased Implementation Roadmap

- **Stage C1 — Theme Tokens, Single-Contract Protocols, `layout_templates.json` & `TreeEngine` BSP Engine**:
  - Add window chrome tokens to `resources/themes/glass/theme.prism` (with `light` and `high-contrast-dark` overrides).
  - Add `resources/wm/layout_templates.json` and shared `prism/contracts/layout_template.{hpp,cpp}`.
  - Extend `LayoutNode`, `LayoutSnapshot`, `WorkspaceCommandOp`, `PrismLayoutNodeV1`, `PrismLayoutStateV1`, `PrismWorkspaceCommandV1`, binary codecs, and launcher forwarding.
  - Implement `TreeEngine` minimize/restore with anchors, `InteractiveEmpty` placeholders, and `ApplyLayoutTemplate`.
- **Stage C2 — Pure `prism-wm` Decoration Mounting Protocol (`prism_window_decoration_v1`), `xdg-decoration-unstable-v1` & BSP Drag-to-Split**:
  - Define `protocols/prism-window-decoration-v1.xml` and implement `WindowDecorationManager` in `prism-wm` (zero FreeType, zero libpng, zero pixel rendering inside compositor!).
  - Wire `wlr_xdg_decoration_manager_v1`, `view->scene_tree` wrapper + `view->xdg_tree` `(0, header_height)` offset, `wlr_scene_subsurface_tree` external decoration mounting, unified `SurfaceEffects` full-tile blur, `start_move` native BSP drag-to-split, and fullscreen top-edge reveal.
- **Stage C3 — `prism-chrome` Lumen/Skia Decoration & Overlay App + `prism-desktop` Interactive Empty Slots**:
  - Add Wayland decoration surface support in `prism/platform/wayland_client` + `prism/host` so `prism-chrome` renders per-window `window_header.prism` headers (Skia + `prism.fonts` + `IconRegistry` + Lumen property-driven macOS optical gem hover/leave animations) AND the `overlay` BSP Layout Switcher Popover + Fullscreen Top-Edge Control Strip.
  - Register `resources/sessions/autostart.d/40-chrome.json`.
  - Extend `prism-desktop` to render `InteractiveEmpty` Snap Assist cards (restore minimized or launch installed app into slot, or dismiss `×`) and preserve minimized-only workspaces in Overview.
- **Stage C4 — `prism-dock` Minimize/Restore Loop, Icon Anchors & Live GPU Verification**:
  - Update `prism-dock` Mid-Right capsule for minimized window visual state, click-to-minimize / click-to-restore toggle, and screen-space icon anchor reporting.
  - Build x86_64 + ARM64, run `check-code-style.py`, run live Intel ADL-N 1080p GPU verification screenshots across all states (normal chrome, hover glyph reveal, BSP layout popover, 2/3/4-split + interactive empty slots, minimize-to-dock & restore, fullscreen + top-edge bar).
