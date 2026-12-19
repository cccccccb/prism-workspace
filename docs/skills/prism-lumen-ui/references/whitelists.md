# Lumen 合法白名单总表（控件 / 属性 / 图标 / Token / 枚举 / Motion）

> 配套技能：`prism-lumen-ui`。**本表是编译器实际认可的精确清单：表中没有的，一律不要自己造！**

---

## 1. 合法控件白名单（共 29 个，内置无需 `import`）

| 分类 | 精确控件名（区分大小写） | 常用位置参数（可省参数名直接传第 1 项） |
| :--- | :--- | :--- |
| 布局容器 | `Card`、`VStack`、`HStack`、`Grid`、`ScrollView`、`Slot`、`Separator` | `Slot(region_name, ...)` |
| 内容展示 | `Text`、`Icon`、`Image`、`Visual`、`Progress`、`VideoSurface` | `Text("...")`、`Icon(.save)`、`Image(asset("a.png"))`、`Progress(0.5)`、`VideoSurface(state.stream_id)` |
| 交互与表单 | `InteractionTarget`、`IconButton`、`Toggle`、`Checkbox`、`RadioGroup`、`Radio`、`SegmentGroup`、`Segment`、`Slider`、`TextField`、`TextArea` | `IconButton(.save)`、`Toggle(state.on)`、`Checkbox(state.on)`、`Slider(state.val)`、`TextField(state.txt)`、`TextArea(state.txt)` |
| 浮层与提示 | `Popup`、`Menu`、`MenuItem`、`MenuBack`、`Tooltip` | `MenuItem("Open")`、`MenuBack("Back")`、`Tooltip("Help")` |

> ❌ 不存在的控件（严禁使用）：`Button`、`Row`、`Column`、`Div`、`Box`、`Span`、`Spacer`、`List`、`ListView`、`Input`、`Switch`、`Label`、`Container`。

---

## 2. 合法属性白名单（共 70 个，区分大小写）

- **尺寸与布局**：`width`、`height`、`flex`、`spacing`、`padding`、`paddingX`、`paddingY`、`inset`、`columns`、`rowHeight`、`align`、`justify`、`anchor`、`overflow`、`clip`、`visible`
- **外观与材质**：`material`（`"window"` / `"card"` / `"panel"` / `"control"`）、`background`、`foreground`、`cornerRadius`、`borderWidth`、`borderColor`、`shadowBlur`、`shadowY`、`shadowColor`、`innerShadowBlur`、`innerShadowY`、`innerShadowColor`、`backdropBlur`、`opacity`
- **变换（放 `Visual` 上）**：`translateX`、`translateY`、`scaleX`、`scaleY`、`scale`（简写，自动展开为 `scaleX`+`scaleY`）、`originX`、`originY`
- **文本与媒体**：`text`、`font`（数字字号）、`lineHeight`、`icon`、`src`（`asset("...")`）、`stream`、`fit`
- **表单与滑块/滚动**：`value`、`checked`、`enabled`、`selectedKey`、`optionKey`、`minimum`、`maximum`、`step`、`sliderPart`、`scrollSpeed`、`scrollPart`、`inputShape`
- **事件与动作**：`action`（也兼容 `onClick`）、`onEdit`、`onChange`、`onCommit`、`gestureAction`、`gestureThreshold`
- **浮层与提示**：`for`、`tooltip`、`tooltipDelayMs`
- **无障碍语义**：`a11y.role`、`a11y.label`、`a11y.value`、`a11y.selected`、`a11y.expose`

> ❌ 不存在的属性（严禁使用）：`borderRadius`、`fontSize`、`fontWeight`、`fontFamily`、`color`、`backgroundColor`、`gap`、`margin`、`marginTop`、`textAlign`、`boxShadow`、`maxWidth`、`minWidth`、`zIndex`、`cursor`、`onPress`、`onTap`。

---

## 3. 合法内置图标白名单（共 42 个，用 `.名称` 书写）

- **文件与编辑**：`.document`、`.document_add`、`.folder`、`.save`、`.layers`、`.close`、`.check`、`.search`、`.plus`、`.minus`、`.refresh`
- **导航与窗口**：`.arrow_left`、`.arrow_right`、`.grid`、`.fullscreen`、`.restore`、`.split_horizontal`、`.split_vertical`
- **媒体与声音**：`.music`、`.play`、`.pause`、`.previous`、`.next`、`.repeat`、`.heart`、`.heart_outline`、`.volume`、`.volume_mute`
- **系统与硬件**：`.settings`、`.cpu`、`.memory`、`.monitor`、`.brush`、`.activity`、`.clock`、`.sun`、`.moon`、`.wifi`、`.wifi_off`、`.power`、`.battery`、`.error`

> 如果需要上述 42 个之外的图标，**绝对不要编造 `.trash`/`.edit`/`.home`/`.star`**，请改用清晰的文字按钮！

---

## 4. 合法主题 `@token` 白名单（适配全部 4 套内置主题与明/暗双配色）

### 颜色 Token（用于 `background` / `foreground` / `borderColor` / `shadowColor`）
- 文本与前景：`@text`、`@mutedText`、`@onAccent`
- 强调与交互：`@accent`、`@accentSoft`、`@hover`、`@focus`、`@none`（全透明）
- 容器与边线：`@windowTint`、`@panelTint`、`@cardTint`、`@controlTint`、`@border`、`@divider`
- 控件与阴影：`@progressTrack`、`@toggleKnob`、`@shadow`、`@innerShadow`、`@inactiveIndicator`

### 数值 Token（用于 `font` / `padding` / `cornerRadius` / `width` / `height`）
- 字号：`@font_heading`（20）、`@font_title`（18）、`@font_body`（14）、`@font_caption`（11）、`@status_font`（12）
- 间距与圆角：`@window_padding`（14）、`@card_radius`（10）、`@control_radius`（10）、`@panel_radius`（12）、`@progress_radius`（3）、`@indicator_radius`（2）
- 按钮与指示条：`@button_size`（32）、`@button_padding`（7）、`@primary_button_width`（48）、`@primary_button_height`（44）、`@indicator_height`（4）

---

## 5. 合法枚举、状态触发器与 Motion 名称白名单

- **`align`**：`.start` | `.center` | `.end` | `.stretch`
- **`justify`**：`.start` | `.center` | `.end` | `.spaceBetween`
- **`anchor`**：`.fill` | `.center` | `.left` | `.right` | `.top` | `.bottom`
- **`overflow`**：`.visible` | `.clip`
- **`fit`**：`.fill` | `.contain` | `.cover`
- **`sliderPart`**：`.track` | `.fill` | `.thumb`
- **`scrollPart`**：`.track` | `.thumb`
- **`a11y.role`**：`.window` | `.toolbar` | `.button` | `.tab` | `.textbox` | `.list` | `.listitem` | `.toggle` | `.slider` | `.status` | `.dialog` | `.menu` | `.menuitem` | `.heading`
- **`on <trigger>`（共 7 个）**：`hovered`、`pressed`、`focused`、`focusVisible`、`dragging`、`selected`、`disabled`
- **`focusRing { ... }` 合法字段（共 4 个）**：`cornerRadius`、`borderWidth`、`borderColor`、`motion`
- **内置 `motion` 名称（共 6 个，加双引号）**：`"control.feedback"`（按钮/控件最常用）、`"panel.visibility"`、`"window.geometry"`、`"group.geometry"`、`"task.open"`、`"task.close"`
- **架构禁用项**：**不存在** `@viewport.width` / `@viewport.height`（窗口宽高全部由 Wayland 合成器 BSP 布局统一计算，客户端不允许读取窗口尺寸）
- **合法基础类型（共 7 个 + 列表）**：`string`、`number`、`bool`、`color`、`icon`、`asset`、`ActionRef`、`list<T>`
