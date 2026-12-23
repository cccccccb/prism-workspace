# Prism 主题（`theme.prism`）与动效（`motion.prism`）精确白名单

> 配套技能：`prism-theme-motion`。本表直接对应实际校验规则，**表中未列出的名称不要编造**。

---

## 1. 主题文件（`theme.prism`）结构与必填清单

支持分层目录发现：`$XDG_DATA_HOME/prism/themes/<id>/theme.prism` > 系统 `share/prism/themes/<id>/theme.prism`。

### 1.1 顶层骨架

**方式 A：稀疏继承主题（推荐，继承 `glass` 或任意已有主题，深度 ≤ 8）**
```prism
import Prism.Theme as D;

export document Default {
    D.Theme("my_theme", name: "My Theme", extends: "glass") {
        // 仅写需要覆写的 D.String / D.Number / D.Color / D.Gradient / D.Palette / D.Material / D.Decoration
        D.String("font_ui", value: "Inter")
        D.Color("accent", value: #FF79C6FF)

        D.Palette("light", polarity: "light", contrast: "normal") {
            D.Color("accent", value: #B83280FF)
        }
    }
}
```

**方式 B：独立根主题（无 `extends:`，必须声明完整核心项）**
```prism
import Prism.Theme as D;

export document Default {
    D.Theme("glass", name: "Prism Glass", motion: "prism", iconTheme: "prism-default") {
        // 1. 字符串 Token：D.String("font_ui", value: "sans")
        // 2. 数值 Token：D.Number("<name>", value: 14) 或引用同类型 Token：value: "@indicator_height"
        // 3. 深色默认颜色：D.Color("<name>", value: #RRGGBBAA)
        // 4. 渐变 Token：D.Gradient("<name>", value: "linear(90deg, ...)")
        // 5. 命名色板块：D.Palette("<id>", polarity: "dark"|"light", contrast: "normal"|"high") { ... }
        // 6. 材质定义（至少 4 个核心材质，扩展材质可用 extends: "<base>"）
        // 7. 窗口装饰（必须恰好 3 个状态）
    }
}
```
- 独立根主题必须提供 `motion:`，指向已存在的 `resources/motions/<motion_id>/motion.prism`（内置：`"prism"`、`"subtle"`、`"instant"`）。
- `D.Layout` 与 `D.Controls` 已移除，不要在主题中声明这两个区块。
- 预算上限：总 Token ≤ **2048**、材质 ≤ **64**、快照编码 Payload ≤ **262144** 字节。

### 1.2 开放色板 `D.Palette`
- 语法：`D.Palette("<palette_id>", polarity: "dark"|"light", contrast: "normal"|"high") { ... }`
- `<palette_id>` 合法字符：`^[a-z0-9][a-z0-9_-]*$`（1..64 字节）；`polarity` 与 `contrast` 可选（默认 `light` 推为 `light`，其余为 `dark`；`contrast` 默认 `normal`）。
- 顶层 Token 自动构成默认 `"dark"` 色板；`glass` 内置 `"dark"`、`"light"`、`"high-contrast-dark"` 三套色板。
- 色板内允许：
  - 覆写基类已声明的同类型 `D.Number`、`D.Color`、`D.String`、`D.Gradient`；
  - 对已有材质做稀疏字段覆写（如 `D.Material("panel", blur: 0, borderWidth: 2)`），不可声明 `extends` 或新增未知材质名。

### 1.3 必填语义材质（4 个核心材质，支持 `extends` 继承）
独立根主题中每个核心 `D.Material` 必须提供以下 13 个基础字段：
```prism
D.Material("window",
    tint: "@windowTint", radius: "@window_radius", blur: "@blur_radius",
    borderWidth: 0, border: "@none",
    shadowBlur: 0, shadowY: 0, shadow: "@none",
    innerShadowBlur: "@local_inner_shadow_blur", innerShadowY: "@inner_shadow_y",
    innerShadow: "@innerShadow", inputShape: "bounds")
```
- **4 个必填名称**：`"window"`、`"panel"`、`"card"`、`"control"`（缺少任意一个会加载失败）。
- **材质稀疏继承**：扩展材质可写 `D.Material("dockTile", extends: "control", tint: "@dockTileTint", border: "@dockTileBorder")`，最大深度 8，自动检测循环。
- **可选外阴影/环境光阴影字段**：`shadowSpread`、`shadowStyle`（`"normal"` | `"outer"`）、`ambientShadowBlur`、`ambientShadowY`、`ambientShadowSpread`、`ambientShadow`。
- `inputShape` 合法值：`"bounds"` 或 `"visible"`。

### 1.4 必填窗口装饰状态（3 个缺一不可）
独立根主题必须声明以下 3 个状态，且 `shape` 固定为 `"window"`：
- `D.Decoration("normal", shape: "window", enabled: true, borderWidth: ..., border: ..., shadowBlur: ..., shadowY: ..., shadow: ...)`
- `D.Decoration("focused", shape: "window", enabled: true, borderWidth: ..., border: "@accent", shadowBlur: ..., shadowY: ..., shadow: ...)`
- `D.Decoration("fullscreen", shape: "window", enabled: false, borderWidth: 0, border: "@none", shadowBlur: 0, shadowY: 0, shadow: "@none")`

### 1.5 应用与 Shell 依赖的核心 Token（新建独立主题时切勿删除）
- **字符串字体 Token**：`font_ui`（默认 `"sans"`）、`font_mono`（默认 `"mono"`）、`font_serif`（默认 `"serif"`）。
- **Shell/BSP 布局与控件数值 Token**（替代原 `D.Layout`/`D.Controls`）：`shell_top_height`、`shell_bottom_height`、`dock_width`、`outer_gap`、`inner_gap`、`control_focus_width`、`toggle_inset`、`toggle_knob_radius`、`toggle_track_radius`、`inner_shadow_y`。
- **通用数值 Token**：`window_padding`、`window_radius`、`window_border_width`、`panel_radius`、`card_radius`、`control_radius`、`control_state_radius`、`font_heading`、`font_title`、`font_body`、`font_caption`、`status_font`、`button_size`、`button_padding`、`primary_button_width`、`primary_button_height`、`indicator_height`、`indicator_radius`、`progress_radius`、`space_xs`/`space_sm`/`space_md`/`space_lg`/`space_section`、`line_body`/`line_caption`/`line_title`/`line_heading`。
- **颜色 Token（随各色板同步维护）**：`windowTint`、`panelTint`、`cardTint`、`controlTint`、`surfaceRaised`、`surfaceWell`、`surfaceWellBorder`、`surfaceItem`、`surfaceItemHover`、`surfaceItemActive`、`text`、`mutedText`、`accent`、`accentSoft`、`paletteRose`、`paletteCyan`、`paletteAmber`、`onAccent`、`border`、`subtleBorder`、`divider`、`hairlineDivider`、`hover`、`hoverSubtle`、`pressedSubtle`、`focus`、`none`、`shadow`、`innerShadow`、`progressTrack`、`toggleKnob`、`controlPrimary`/`controlPrimaryHover`/`controlPrimaryPressed`/`controlPrimaryText`、`controlDisabled`/`controlDisabledText`、`controlSecondary`、`controlOutline`、`controlFocus`、`controlError`、`controlField`、`controlDanger`/`controlDangerHover`/`controlDangerPressed`/`controlDangerText`、`feedbackSuccess`/`successSurface`/`successBorder`、`feedbackWarning`/`warningSurface`/`warningBorder`、`feedbackError`/`dangerSurface`/`dangerBorder`、`infoSurface`/`infoBorder`。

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
