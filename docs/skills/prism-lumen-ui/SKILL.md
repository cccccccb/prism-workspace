---
name: prism-lumen-ui
description: Design, author, and validate Prism desktop user interfaces using the Lumen (.prism) declarative UI language, presets, semantic theme tokens, BSP responsive sizing, and accessibility metadata. Use for building or reviewing Prism app UIs, layouts, and visual fidelity.
---

# Prism Lumen 前端界面编写手册（`prism-lumen-ui`）

> 面向**从未写过 `.prism` 的小白 / AI**。本文只讲**怎么写对、有哪些合法关键字/属性/图标/Token、怎么校验**，不讲编译器或渲染引擎内部原理。

---

## 🚨 STOP：写第一行 `.prism` 之前强制执行（禁止跳过、禁止靠其他框架经验猜写）

Lumen **不是** CSS、不是 SwiftUI、不是 Flutter、不是 QML、也不是 React！凭经验猜属性名 100% 会编译失败。动手前**必须**：

1. **查白名单再写**：打开并核对 [合法控件、属性、图标与 Token 白名单](references/whitelists.md)。凡是不在白名单里的控件名、属性名、图标名、Token 名，**一律禁止使用或编造**。
2. **先看模板再起稿**：不要从空白文件凭空硬写，优先从 `assets/templates/` 复制对应骨架改写：
   - 通用按钮/行预设：[presets.prism](assets/templates/presets.prism)
   - 列表 + 状态面板 + 窄窗适配：[status_card.prism](assets/templates/status_card.prism)
   - 滑块 + 开关 + 视频画面：[media_slider.prism](assets/templates/media_slider.prism)
3. **写完必须过真实校验**：每写完或修改 `.prism`，必须跑 `prismc compile` 或 MCP 的 `prism_lumen_validate` 拿到 0 报错结果；**未校验通过绝对禁止交付**。

---

## ❌ 高危“自作聪明”幻觉黑名单（AI 最常犯的 13 个错）

| ❌ 绝对禁止（自作聪明瞎编） | ✅ 唯一正确写法 |
| :--- | :--- |
| 编造控件：`Button`、`Row`、`Column`、`Div`、`Box`、`Spacer`、`Input`、`List` | 用合法控件：`InteractionTarget` + `Visual`、`HStack`、`VStack`、`Card`、`TextField`/`TextArea`、`ScrollView` + `for` |
| 编造属性：`borderRadius`、`fontSize`、`color`、`backgroundColor`、`gap`、`margin`、`boxShadow` | 精确属性：`cornerRadius`、`font`、`foreground`、`background`、`spacing`、`padding`、`shadowBlur`/`shadowY`/`shadowColor`（排版属性为 `fontFamily`、`fontWeight`、`fontStyle`、`letterSpacing`、`textAlign`、`wrap`、`maxLines`、`ellipsis`） |
| 写旧版 DSL 语法：`import Prism.Controls as U;` / `export document Default` | Lumen 内置全部控件无需 `import`；跨文件模块统一用 `use ./ui/presets { ... }` |
| 在 `app` 里写 `body { ... }` 或 `view { ... }` | `app` 里的主界面块关键字固定叫 **`layout { ... }`** |
| 把类型写成 `int`、`float`、`double`、`boolean`、`List<T>` | 合法基础类型只有：`string`、`number`、`bool`、`color`、`icon`、`asset`、`ActionRef`、`list<T>` |
| 把 `state` 或 `actions` 字段命名为 `count` | **禁止命名 `count`**（`prismc emit-cpp` 生成枚举哨兵 `LocalSlot::Count` 会编译冲突），改名 `total` / `value` / `item_count` |
| 试图读取窗口尺寸：`@viewport.width` / `@viewport.height` / `window.width` | **严禁使用！客户端无法也不允许获取窗口宽高**（窗口尺寸全部由 Wayland 合成器 BSP 自动平铺计算）；窄窗适配一律用 `flex`、`overflow: .clip`、自然高度、`ScrollView(flex: 1)` 或 `local` 紧凑开关 |
| 列表循环加逗号或冒号：`for x in list, key: x.id` | 正确语法：**`for x in state.items key x.id { ... }`**（空格分隔、无逗号、无冒号） |
| 图片路径重复加前缀：`asset("assets/cover.png")` | 正确写法：**`asset("cover.png")`**（`assets/` 目录会自动映射，重加前缀会导致找不到图） |
| 写空壳 `Slider(...) {}` | `Slider` **必须**写齐 3 个 `Visual` 子节点：`sliderPart: .track`、`sliderPart: .fill`、`sliderPart: .thumb` |
| 编造不存在的图标：`.home`、`.edit`、`.star`、`.bell`、`.menu` | 使用 [whitelists.md](references/whitelists.md) 中的 `.名称` 内置枚举图标，或直接传主题符号图标名（如 `Icon("warning")`、`Icon("info")`、`Icon("trash")`），无匹配图标用文字按钮 |
| 编造不存在的 Token：`@spacing_md`、`@bg`、`@primary`、`@gray` | 只能使用 [whitelists.md](references/whitelists.md) 中的真实颜色/数值 `@token` |
| 把 `scale`/`translate`/`opacity` 变换或 `background` 过渡写到不支持该属性的 `Text` 上，或把 2 条设置项用 `flex: 1` 拉成巨型空卡片 | 变换类（`opacity`/`scale`/`translateX/Y`）挂在 `Visual` 上；非变换外观属性（`background`/`foreground`/`cornerRadius`/`borderWidth`/`borderColor`/`shadow*`/`innerShadow*`）的 `on <state>` 状态规则与 `motion(...)` 过渡可直接挂在 `InteractionTarget` 内部任意允许该属性的容器或控件上，无需额外套 `Visual`；设置页按自然高度排布，超出才用 `ScrollView(flex: 1)` |

---

## 小白从零写界面的 5 步操作法

1. **列接口表**：先写清本页有哪些 `state` 字段、哪些 `actions`（带什么参数类型）、哪些只在界面内切换的 `local` 状态（例如 `local compact: bool = false`）。
2. **搭根骨架**：根容器固定写成：
   ```prism
   Card(material: "window", padding: @window_padding, clip: true,
        a11y.role: .window, a11y.label: "你的应用名") { ... }
   ```
   内层卡片用 `material: "card"`，不要多层叠加 `@window_padding`。
3. **写交互与样式**：
   - 把可复用按钮样式放到 `ui/presets.prism`（`pub preset` + `pub component`），主文件用 `use ./ui/presets { ... }` 引入。
   - 点击区域放 `InteractionTarget(action: actions.xxx(), a11y.label: "...")`，缩放/变色动画放里面的 `Visual(preset: ...)`（避免按下缩放导致点击区抖动）。
   - 动画必须严格遵守 **4 类正交唯一写法**（严禁混写或自创变体）：
     1. **离散交互态**：在 `preset` 内写 `on hovered / pressed / focused { ... }` + `motion (...): "control.feedback"`；双轴等比缩放统一写 `scale`（不要写 `scaleX, scaleY`），仅单轴拉伸才写 `scaleX`/`scaleY`。
     2. **连续数学/空间/跨节点联动**（波浪、磁吸、滚动视差、兄弟 `ref`、边缘回调）：使用标准库或自定义 `behavior` + `attach` + `watch`（例如 `use prism::motion::axis_wave { AxisWave }`）。
     3. **文本/数字滚动**：使用原生 `Text(..., textMotion: .numericRoll | .crossSlide)` 并配对 `motion (text): "digit.tick" | "panel.visibility"`（编译期强制双向配对；**禁止**拆分单个字符用 `Visual(key: glyph)` 拼假滚轮）。
     4. **挂载进出场与布局重排**：在 `preset` 或 `Visual` 内声明带显式 `motion:` 的 `enter { ... }` / `exit { ... }`（`Visual` 严禁包裹 `InteractionTarget` 等交互控件）；布局几何 FLIP 统一复用 `motion (layout): "group.geometry"`。
4. **做 BSP 流式自适应与内容贴合**：客户端**不能**读取窗口尺寸（无 `@viewport.*`），全部窗口尺寸由 Wayland 合成器 BSP 平铺计算。单行标题用 `flex: 1` + `maxLines: 1` + `ellipsis: true`（或 `overflow: .clip`），多行长文本用 `wrap: .word`；需要按内容包紧的卡片或按钮直接写 `fitHeight: true` / `fitWidth: true` 并配合 `minWidth`/`maxWidth`/`minHeight`/`maxHeight`（例如 `InteractionTarget(fitWidth: true, minWidth: 72, maxWidth: 148, height: 30)`），**不要在 C++ 里按字符数手算宽高**；固定顶栏/底栏放在 `ScrollView(flex: 1)` 外面，操作按钮保持紧凑尺寸（如 `32×32` 图标按钮），必要时用 `local` 布尔开关切换精简显示。
5. **跑校验闭环**：
   - 终端校验：`prismc compile <entry.prism> -o /tmp/check.pir`
   - 或通过 MCP：`prism_lumen_validate(file_path="/abs/path/to/app.prism")`
   - 若报错，按报出的精确 `line:column` 对照 [语法与避坑手册](references/lumen-grammar-and-pitfalls.md) 修复，重跑直到 0 错误。

---

## 必须按需查阅的详细手册

- **完整白名单字典（29 控件 + 全部合法属性 + 11 个纯内置函数 + 42 图标 + 全套 Token/Motion/枚举）**：[references/whitelists.md](references/whitelists.md)（写 UI 前**必读**）
- **从零语法示例与正反对比避坑表**：[references/lumen-grammar-and-pitfalls.md](references/lumen-grammar-and-pitfalls.md)
- **视觉字号、间距尺度、命中区与 BSP 窄窗设计规范**：[references/design-system.md](references/design-system.md)

---

## 🏁 交付退出门禁（未全部打勾严禁宣称“已完成”）

- [ ] 已执行 `prismc compile <entry.prism> -o /tmp/check.pir` 或 `prism_lumen_validate(...)`，并看到真实 `ok` 输出（0 错误）。
- [ ] 全文件无白名单之外的控件名、属性名、图标名、Token 名，且无名为 `count` 的 `state`/`action` 字段。
- [ ] 所有图片路径均为 `asset("相对assets内路径")`（不含 `assets/` 前缀）。
- [ ] 所有 `Slider` 含齐 3 个 `sliderPart` `Visual`；所有列表循环均带 `key <expr>`；所有可点击目标均有清晰的 `a11y.label`。
- [ ] 明暗配色均使用语义 `@token`，且窄窗（≤ 400px）主操作完整可见不裁切。
