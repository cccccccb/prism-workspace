---
name: prism-theme-motion
description: Author, customize, and verify Prism desktop themes (theme.prism) and motion packs (motion.prism), including theme inheritance (extends), open named palettes (dark/light/high-contrast), string font tokens, semantic materials, window decorations, and transition timings. Use when creating or tuning Prism visual themes or animation curves.
---

# Prism 主题与动效编写手册（`prism-theme-motion`）

> 面向**零基础主题/动效作者与 AI**。本文只讲**文件放哪、怎么写对、有哪些必填项与合法值、怎么验证生效**，不讲底层主题编译器与合成器原理。

---

## 🚨 STOP：写第一行主题/动效前强制执行（禁止跳过、禁止混淆语法）

1. **绝不要用应用 UI 的 Lumen 语法写主题/动效！**
   - 应用界面（`app.prism`）用 `app Name { state {} layout {} }`；
   - **主题和动效文件用完全不同的作者语法**：
     - 主题固定以 `import Prism.Theme as D;` + `export document Default { D.Theme(...) { ... } }` 开头；
     - 动效固定以 `import Prism.Motion as D;` + `export document Default { D.MotionSet(...) { ... } }` 开头。
   - **禁止**对 `theme.prism` 或 `motion.prism` 运行 `prismc compile`（`prismc` 只编译应用 `.prism`）！
2. **优先通过 `extends: "glass"` 稀疏继承，无需复制 280 行样板**：
   - 绝大多数自定义主题只需写 `D.Theme("<新id>", name: "...", extends: "glass") { ... }`，只覆写差异 Token、色板或材质即可，自动继承全部基础 Token、材质、`light`/`high-contrast-dark` 色板、装饰与动效。
   - 若确实要写完全独立根主题，请参考基准 [resources/themes/glass/theme.prism](../../../resources/themes/glass/theme.prism)。
   - 新增动效优先用 `extends: "prism"` 稀疏继承，或复制 [assets/templates/sample_motion.prism](assets/templates/sample_motion.prism) 到 `resources/motions/<新id>/motion.prism`（用户免编译放 `$XDG_DATA_HOME/prism/motions/<新id>/motion.prism`）。
3. **不要再写已废弃的 `D.Layout` / `D.Controls` 区块**，也不要向系统主题塞入应用私有 Token（使用通用 `@accent` / `@paletteRose` / `@paletteCyan` / `@paletteAmber`）。修改任何字段前先查 [主题与动效精确字段白名单](references/theme-and-motion-schema.md)。

---

## ❌ 高危“自作聪明”黑名单（踩中直接被拒绝加载）

| ❌ 绝对禁止（自作聪明 / 凭 CSS 经验乱写） | ✅ 唯一正确做法 |
| :--- | :--- |
| 用 Lumen 写法写主题：`app MyTheme { ... }` 或用 `prismc` 编译主题 | 必须使用 `import Prism.Theme as D; export document Default { D.Theme("<id>", name: "...", extends: "glass") { ... } }` |
| 写已移除的 `D.Layout(...)` 或 `D.Controls(...)` | 布局与控件参数已全部收敛为标准 `D.Number` / `D.Color` Token（如 `outer_gap`、`inner_gap`、`control_focus_width`、`toggle_knob_radius`） |
| 颜色写成 CSS 格式：`#FFF`、`#1A2B3C`、`rgba(255,255,255,0.5)` | **必须写成 8 位含透明度的 `#RRGGBBAA`**（例如 `#F4F7FCFF`、`#00000000`） |
| 独立根主题漏写 4 个核心语义材质或 3 个窗口装饰态 | 独立根主题（无 `extends`）必须包含 `"window"`/`"panel"`/`"card"`/`"control"` 四材质及 `"normal"`/`"focused"`/`"fullscreen"` 三装饰；用 `extends: "glass"` 时自动继承 |
| 在 `D.Palette(...)` 里写基类未声明的新 Token，或给色板内材质加 `extends` | `D.Palette` 只能覆写基类已存在的同类型 Token 或已有材质字段（例如 `D.Material("panel", blur: 0, borderWidth: 2)`） |
| 色板名包含大写字母、空格或点号（如 `"High Contrast"`） | 色板 ID 必须匹配 `^[a-z0-9][a-z0-9_-]*$`（例如 `"dark"`、`"light"`、`"high-contrast-dark"`） |
| 编造不存在的缓动名：`"ease"`、`"bounce"`、`"spring"` 放进 `D.Timing` | `D.Timing` 的 `easing` 支持 4 个命名缓动（`"linear"` / `"easeInCubic"` / `"easeOutCubic"` / `"easeInOutCubic"`）以及 `"cubic-bezier(x1, y1, x2, y2)"`（`x1, x2 ∈ [0, 1]`）；弹簧曲线用独立块 `D.Spring("name", responseMs: 300, dampingRatio: 0.90)` |
| 动效时长写小数或负数：`durationMs: 120.5` / `-10` | `durationMs` 必须是 **`0` 到 `10000`**、`delayMs` 为 **`0` 到 `5000`** 的整数毫秒；`D.Spring` 的 `responseMs` 范围 `[10, 5000]`、`dampingRatio` 范围 `[0.1, 10.0]`、`maxDurationMs` 范围 `[50, 15000]` |
| 动效 ID 或主题 ID 带点号，或与目录名不一致 | 目录名与 ID 必须完全一致且**不含 `.`**（例如 `resources/motions/crisp/motion.prism` ↔ `D.MotionSet("crisp")`） |
| 写已移除的 `D.TaskPresentation` / `D.PanelHidden` / `D.OwnerOpen` / `D.PanelProjection`，或在编排里缺子块 | 统一使用开放命名编排 `D.Choreography("<name>")`（弹窗用 `"dialog.modal"`），内部必须写齐 `D.EnterPose`、`D.BackgroundPose`、`D.Projection` 三个子块 |

---

## 小白新建/修改主题与动效的 5 步操作法

1. **确定文件位置与 ID**：
   - 系统内置主题放 `resources/themes/<theme_id>/theme.prism`（构建自动安装到 `share/prism/themes/`）
   - 用户热扩展主题可直接放到 `$XDG_DATA_HOME/prism/themes/<theme_id>/theme.prism`（默认 `~/.local/share/prism/themes/`），免重编译、优先级高于系统主题
   - 系统动效放 `resources/motions/<motion_id>/motion.prism`；用户热扩展动效可直接放到 `$XDG_DATA_HOME/prism/motions/<motion_id>/motion.prism`，支持 `extends: "prism"` 稀疏继承与 `reducedMotion: true` 减弱动效标志
2. **用 `extends: "glass"` 稀疏声明差异**：
   - 例如只需改主强调色、字体和自定义色板：
     ```prism
     import Prism.Theme as D;
     export document Default {
         D.Theme("nord_frost", name: "Nord Frost", extends: "glass") {
             D.String("font_ui", value: "Inter")
             D.Color("accent", value: #88C0D0FF)
             D.Palette("light", polarity: "light", contrast: "normal") {
                 D.Color("accent", value: #2E6F8EFF)
             }
         }
     }
     ```
   - 材质可复用继承：`D.Material("dockTile", extends: "control", tint: "@dockTileTint", border: "@dockTileBorder")`。
3. **调优明暗对比度与圆角一致性**：
   - 核对 `dark`、`light`、`high-contrast-dark` 等所有色板的 `@text` / `@mutedText` / `@controlPrimaryText` 可读性。
   - 若设计直角主题，参考 [square/theme.prism](../../../resources/themes/square/theme.prism) 将圆角与阴影 Token 覆写为 `0`。
4. **安装或落盘并检查发现列表**：
   - 系统主题需重新安装到运行前缀；用户 XDG 主题落盘后直接生效。
   - 运行 `prism-msg list_themes` / `prism-msg list_motions` 或调用 MCP `list_themes` / `list_motions` 确认新主题、色板与动效包被正确识别（无编译报错）。
5. **实机 / MCP 多色板与动效验收**：
   - 通过 `prism-mcp`（配合 `$prism-desktop-operator`）依次调用：
     - `prism_window_control(op="list_themes")` / `prism_window_control(op="list_motions")` → 确认 `<theme_id>` / `<motion_id>` 出现在清单中
     - `prism_window_control(op="set_theme", value="<theme_id>")` → 确认 `ok == true` 且 `result.status == "applied"`
     - `prism_window_control(op="set_color_scheme", value="dark" | "light" | "high-contrast-dark")` → 确认全部 `ok == true`
     - `prism_window_control(op="set_motion", value="<motion_id>" | "theme")` → 确认动效包独立切换生效且 `"theme"` 可恢复跟随主题默认动效
   - 若返回 `theme_rejected`，原样读取 `error.message` 修正对应字段后重测。

---

## 必须按需查阅的详细手册与模板

- **完整主题/动效必填区块、Token 清单、4 缓动与 6 过渡名白名单**：[references/theme-and-motion-schema.md](references/theme-and-motion-schema.md)
- **可直接复制的动效包模板**：[assets/templates/sample_motion.prism](assets/templates/sample_motion.prism)
- **内置生产基准参考**：[glass/theme.prism](../../../resources/themes/glass/theme.prism)、[square/theme.prism](../../../resources/themes/square/theme.prism)、[translucent/theme.prism](../../../resources/themes/translucent/theme.prism)、[prism/motion.prism](../../../resources/motions/prism/motion.prism)

---

## 🏁 交付退出门禁（未全部通过严禁回复“已完成”）

- [ ] 文件路径与 `D.Theme("<id>")` / `D.MotionSet("<id>")` 名称完全一致且不含 `.`。
- [ ] 未使用已移除的 `D.Layout` / `D.Controls` 或应用私有 Token；所有颜色均为 `#RRGGBBAA`。
- [ ] 动效包所有 `D.Timing` 的 `easing` 均在 4 项命名缓动或合法 `"cubic-bezier(...)"` 内，`D.Spring` 参数在合法区间，7 个标准过渡名齐全（或通过 `extends: "prism"` 继承），编排使用 `D.Choreography("<name>")`。
- [ ] 已通过 `list_themes` / `list_motions` 与 `set_theme` / `set_color_scheme` / `set_motion` 验证通过（非 `rejected`）；若当前无运行会话，明确写明“仅静态核对，待会话实测”。
