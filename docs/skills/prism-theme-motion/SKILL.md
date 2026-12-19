---
name: prism-theme-motion
description: Author, customize, and verify Prism desktop themes (theme.prism) and motion packs (motion.prism), including dark/light palettes, semantic materials, window decorations, and transition timings. Use when creating or tuning Prism visual themes or animation curves.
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
2. **先复制现成主题再改，绝不从空文件手敲**：
   - 新增主题请完整复制 [resources/themes/glass/theme.prism](../../../resources/themes/glass/theme.prism) 到 `resources/themes/<新id>/theme.prism` 再修改数值与颜色，避免漏掉必填 token。
   - 新增动效请复制 [assets/templates/sample_motion.prism](assets/templates/sample_motion.prism) 到 `resources/motions/<新id>/motion.prism`。
3. **修改任何字段前先查必填清单与白名单**：打开 [主题与动效精确字段白名单](references/theme-and-motion-schema.md)，严禁编造缓动名、材质名或 CSS 颜色格式。

---

## ❌ 高危“自作聪明”黑名单（踩中直接被拒绝加载）

| ❌ 绝对禁止（自作聪明 / 凭 CSS 经验乱写） | ✅ 唯一正确做法 |
| :--- | :--- |
| 用 Lumen 写法写主题：`app MyTheme { ... }` 或用 `prismc` 编译主题 | 必须使用 `import Prism.Theme as D; export document Default { D.Theme("<id>", name: "...", motion: "<motion_id>") { ... } }` |
| 颜色写成 CSS 格式：`#FFF`、`#1A2B3C`、`rgba(255,255,255,0.5)` | **必须写成 8 位含透明度的 `#RRGGBBAA`**（例如 `#F4F7FCFF`、`#00000000`） |
| 漏写 4 个核心语义材质中的任意一个 | `D.Material` **必须完整包含** `"window"`、`"panel"`、`"card"`、`"control"`，缺一报错 |
| 漏写 3 个窗口装饰态中的任意一个 | `D.Decoration` **必须完整包含** `"normal"`、`"focused"`、`"fullscreen"` 且 `shape: "window"` |
| 只改了深色配色，忘了同步 `D.Palette("light")` | 顶层 `D.Color(...)` 是 `dark` 配色；`D.Palette("light") { ... }` 内必须补齐所有会随明暗变化的颜色，否则切浅色模式文字隐身 |
| 编造不存在的缓动函数：`"ease"`、`"spring"`、`"bounce"`、`"cubic-bezier(...)"` | `easing` 白名单**只有 4 个**：`"linear"`、`"easeInCubic"`、`"easeOutCubic"`、`"easeInOutCubic"` |
| 动效时长写小数或负数：`durationMs: 120.5` / `-10` | `durationMs` 必须是 **`0` 到 `10000` 的整数毫秒** |
| 动效 ID 或主题 ID 带点号，或与目录名不一致 | 目录名与 ID 必须完全一致且**不含 `.`**（例如 `resources/motions/crisp/motion.prism` ↔ `D.MotionSet("crisp")`） |
| `D.TaskPresentation` 里只写 1–2 个子块 | 若声明 `D.TaskPresentation`，必须写齐 `D.PanelHidden`、`D.OwnerOpen`、`D.PanelProjection` 三个子块 |

---

## 小白新建/修改主题与动效的 5 步操作法

1. **确定文件位置与 ID**：
   - 主题放 `resources/themes/<theme_id>/theme.prism`
   - 动效放 `resources/motions/<motion_id>/motion.prism`
   - 构建系统会自动扫描并安装到 `share/prism/themes/` 与 `share/prism/motions/`，无需手改 CMake。
2. **基于内置基准复制修改**：
   - 主题从 `resources/themes/glass/theme.prism`（圆角玻璃态）或 `resources/themes/square/theme.prism`（硬朗直角）复制，先改 `D.Theme("<id>", name: "<显示名>", motion: "<motion_id>")`。
   - 保持全部必填 `D.Number`、`D.Color`、`D.Palette("light")`、`D.Material`、`D.Layout`、`D.Decoration`、`D.Controls` 齐全（逐项对照 [schema 手册](references/theme-and-motion-schema.md)）。
3. **调优明暗对比度与圆角一致性**：
   - `dark` 模式确保 `@text` 在 `@windowTint` / `@cardTint` 上清晰可读；`light` 模式同样核对 `@text`、`@mutedText`、`@onAccent`、`@controlPrimaryText` 对比度。
   - 若设计直角主题，将 `@window_radius`、`@panel_radius`、`@card_radius`、`@control_radius` 统一设为 `0`。
4. **重新构建并安装到运行前缀**（将新文件同步进 `share/prism/themes/` 或 `share/prism/motions/`）。
5. **实机 / MCP 双配色验收**：
   - 通过 `prism-mcp`（配合 `$prism-desktop-operator`）依次调用：
     - `prism_window_control(op="set_theme", value="<theme_id>")` → 确认 `ok == true` 且 `result.status == "applied"`
     - `prism_window_control(op="set_color_scheme", value="dark")` → 确认 `ok == true`
     - `prism_window_control(op="set_color_scheme", value="light")` → 确认 `ok == true`
   - 若返回 `theme_rejected`，原样读取 `error.message` 修正对应缺失/非法字段后重装重测。

---

## 必须按需查阅的详细手册与模板

- **完整主题/动效必填区块、Token 清单、4 缓动与 6 过渡名白名单**：[references/theme-and-motion-schema.md](references/theme-and-motion-schema.md)
- **可直接复制的动效包模板**：[assets/templates/sample_motion.prism](assets/templates/sample_motion.prism)
- **内置生产基准参考**：[glass/theme.prism](../../../resources/themes/glass/theme.prism)、[square/theme.prism](../../../resources/themes/square/theme.prism)、[prism/motion.prism](../../../resources/motions/prism/motion.prism)

---

## 🏁 交付退出门禁（未全部通过严禁回复“已完成”）

- [ ] 文件路径与 `D.Theme("<id>")` / `D.MotionSet("<id>")` 名称完全一致且不含 `.`。
- [ ] 所有颜色均为 `#RRGGBBAA`，4 个语义材质与 3 个装饰状态无遗漏，`dark` 与 `light` 双配色完整。
- [ ] 动效包所有 `easing` 均在 4 项白名单内，`durationMs` 为 `0..10000` 整数，6 个标准过渡名齐全。
- [ ] 已重新安装并在运行会话中验证 `set_theme` + `dark`/`light` 均被接受（非 `rejected`）；若当前无运行会话，明确写明“仅静态核对，待会话实测”。
