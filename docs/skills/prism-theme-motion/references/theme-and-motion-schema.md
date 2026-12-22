# Prism 主题（`theme.prism`）与动效（`motion.prism`）精确白名单

> 配套技能：`prism-theme-motion`。本表直接对应实际校验规则，**表中未列出的名称不要编造**。

---

## 1. 主题文件（`resources/themes/<id>/theme.prism`）结构与必填清单

### 1.1 顶层骨架
```prism
import Prism.Theme as D;

export document Default {
    D.Theme("my_theme", name: "My Theme", motion: "prism") {
        // 1. 数值 Token：D.Number("<name>", value: 14) 或引用已有 Token：value: "@indicator_height"
        // 2. 深色默认颜色：D.Color("<name>", value: #RRGGBBAA)
        // 3. 浅色覆盖块：D.Palette("light") { D.Color(...) ... }
        // 4. 材质定义（至少 4 个必填语义材质）
        // 5. D.Layout(...)（必须恰好 1 个）
        // 6. D.Decoration(...)（必须恰好 3 个状态）
        // 7. D.Controls(...)（必须恰好 1 个）
    }
}
```
- `motion:` 必须指向 `resources/motions/<motion_id>/motion.prism` 中已存在的动效包（内置：`"prism"`、`"subtle"`、`"instant"`）。

### 1.2 必填语义材质（4 个缺一不可）
每个 `D.Material` 必须提供以下 13 个字段：
```prism
D.Material("window",
    tint: "@windowTint", radius: "@window_radius", blur: "@blur_radius",
    borderWidth: 0, border: "@none",
    shadowBlur: 0, shadowY: 0, shadow: "@none",
    innerShadowBlur: "@local_inner_shadow_blur", innerShadowY: "@inner_shadow_y",
    innerShadow: "@innerShadow", inputShape: "bounds")
```
- **4 个必填名称**：`"window"`、`"panel"`、`"card"`、`"control"`（重名或缺少任意一个都会加载失败）。
- **常用扩展材质**（内置 Shell 使用，建议保留）：`"dockTile"`、`"album"`。
- `inputShape` 合法值：`"bounds"` 或 `"visible"`。

### 1.3 必填窗口装饰状态（3 个缺一不可）
必须恰好声明以下 3 个状态，且 `shape` 固定为 `"window"`：
- `D.Decoration("normal", shape: "window", enabled: true, borderWidth: ..., border: ..., shadowBlur: ..., shadowY: ..., shadow: ...)`
- `D.Decoration("focused", shape: "window", enabled: true, borderWidth: ..., border: "@accent", shadowBlur: ..., shadowY: ..., shadow: ...)`
- `D.Decoration("fullscreen", shape: "window", enabled: false, borderWidth: 0, border: "@none", shadowBlur: 0, shadowY: 0, shadow: "@none")`

### 1.4 必填 `D.Layout` 与 `D.Controls`（各恰好 1 个）
```prism
D.Layout(
    topbarSurfaceHeight: "@shell_top_height",
    dockSurfaceHeight: "@shell_bottom_height",
    dockMaxWidth: "@dock_width",
    outerGap: "@outer_gap",
    innerGap: "@inner_gap"
)

D.Controls(
    hover: "@hover", focus: "@focus", toggleKnob: "@toggleKnob",
    focusWidth: 2, toggleInset: 2, toggleKnobRadius: 9,
    toggleTrackRadius: 11, innerShadowY: "@inner_shadow_y"
)
```

### 1.5 应用与 Shell 依赖的核心 Token（新建主题时切勿删除）
- **数值 Token**：`window_padding`、`window_radius`、`panel_radius`、`card_radius`、`control_radius`、`font_heading`、`font_title`、`font_body`、`font_caption`、`status_font`、`button_size`、`button_padding`、`primary_button_width`、`primary_button_height`、`indicator_height`、`indicator_radius`、`progress_radius`、`space_xs`/`space_sm`/`space_md`/`space_lg`/`space_section`、`line_body`/`line_caption`/`line_title`/`line_heading`、`outer_gap`、`inner_gap`、`shell_top_height`、`shell_bottom_height`、`dock_width`。
- **颜色 Token（`dark` 与 `D.Palette("light")` 双份）**：`windowTint`、`panelTint`、`cardTint`、`controlTint`、`surfaceRaised`、`surfaceWell`、`surfaceWellBorder`、`surfaceItem`、`surfaceItemHover`、`surfaceItemActive`、`text`、`mutedText`、`accent`、`accentSoft`、`onAccent`、`border`、`subtleBorder`、`divider`、`hairlineDivider`、`hover`、`hoverSubtle`、`pressedSubtle`、`focus`、`none`、`shadow`、`innerShadow`、`progressTrack`、`toggleKnob`、`controlPrimary`/`controlPrimaryHover`/`controlPrimaryPressed`/`controlPrimaryText`、`controlDisabled`/`controlDisabledText`、`controlSecondary`、`controlOutline`、`controlFocus`、`controlError`、`controlField`、`controlDanger`/`controlDangerHover`/`controlDangerPressed`/`controlDangerText`、`feedbackSuccess`/`successSurface`/`successBorder`、`feedbackWarning`/`warningSurface`/`warningBorder`、`feedbackError`/`dangerSurface`/`dangerBorder`、`infoSurface`/`infoBorder`。

---

## 2. 动效文件（`resources/motions/<id>/motion.prism`）精确白名单

### 2.1 合法 `easing`（仅 4 个，区分大小写）
- `"linear"`
- `"easeInCubic"`
- `"easeOutCubic"`
- `"easeInOutCubic"`

### 2.2 6 个标准命名过渡（必须全部映射到已定义的 `D.Timing`）
| 过渡名 | 适用场景 | 推荐时长范围 |
| :--- | :--- | :--- |
| `"group.geometry"` | WM 窗口组几何变动 | 160–240 ms（`instant` 为 0） |
| `"window.geometry"` | 单个窗口平铺/位置变动 | 160–240 ms |
| `"panel.visibility"` | 浮层/面板显隐 | 90–140 ms |
| `"control.feedback"` | 按钮/交互控件悬停、按下、焦点环 | 80–120 ms |
| `"task.open"` | 共享任务弹窗打开 | 120–180 ms |
| `"task.close"` | 共享任务弹窗关闭 | 100–140 ms |

### 2.3 规则约束
- `D.MotionSet("<id>")` 的 `id` 不能包含 `.`，且须与所在目录名一致。
- `D.Timing("<name>", durationMs: <int>, easing: "<4选1>")`：`durationMs` 为 `0..10000` 整数，最多 64 条且不能重名。
- `D.TaskPresentation` 若出现，内部必须恰好包含 `D.PanelHidden`、`D.OwnerOpen`、`D.PanelProjection` 各 1 个（不可缺、不可重复）。
