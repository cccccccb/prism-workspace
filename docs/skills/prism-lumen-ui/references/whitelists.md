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

## 2. 合法属性白名单（区分大小写）

- **尺寸与布局**：`width`、`height`、`fitWidth`、`fitHeight`、`minWidth`、`maxWidth`、`minHeight`、`maxHeight`、`x`、`y`、`flex`、`spacing`、`padding`、`paddingX`、`paddingY`、`inset`、`columns`、`rowHeight`、`align`、`justify`、`anchor`、`overflow`、`clip`、`visible`
- **外观与材质**：`material`（`"window"` / `"card"` / `"panel"` / `"control"`）、`background`、`foreground`、`cornerRadius`、`borderWidth`、`borderColor`、`shadowBlur`、`shadowX`、`shadowY`、`shadowSpread`、`shadowStyle`（`.normal` / `.outer`）、`shadowColor`、`innerShadowBlur`、`innerShadowY`、`innerShadowColor`、`backdropBlur`、`opacity`
- **变换与动效身份**：`translateX`、`translateY`、`scaleX`、`scaleY`、`scale`（简写，自动展开为 `scaleX`+`scaleY`）、`originX`、`originY`（变换放 `Visual` 上）；表面局部几何锚点导出：`surfaceAnchor`（字符串键，供宿主安全绑定合成器转场锚点）；元素身份/布局 FLIP 特殊参数：`key`（重挂身份）、`sharedKey`（跨容器/跨列表 FLIP 共享身份）、`ref`（同视图跨节点信号引用），块级声明 `motion (layout): "group.geometry"`、`enter { ..., motion: "..." }`、`exit { ..., motion: "..." }`、`attach <Behavior>(...)`、`watch (<expr>) -> ...`
- **文本与媒体**：`text`、`placeholder`、`placeholderColor`、`font`（数字字号）、`lineHeight`、`fontFamily`（字符串或主题字体 Token，如 `@font_ui` / `@font_mono` / `@font_serif`、`"sans"` / `"serif"` / `"mono"` / `"cjk"` / `"emoji"` 或具体字体族名）、`fontWeight`、`fontStyle`、`letterSpacing`、`textAlign`、`wrap`、`maxLines`、`ellipsis`、`textMotion`（`Text` 专用字形过渡模式：`.none` / `.numericRoll` / `.crossSlide`，配合 `motion (text): "<token>"` 使用）、`icon`、`src`（`asset("...")`）、`stream`、`fit`
- **表单与滑块/滚动**：`value`、`checked`、`enabled`、`selectedKey`、`optionKey`、`minimum`、`maximum`、`step`、`sliderPart`、`scrollSpeed`、`scrollPart`、`inputShape`
- **事件与动作**：`action`（点击激活）、`onEdit`（文本实时编辑）、`onChange`（连续值预览，如滑块拖动中）、`onCommit`（值提交 / `TextField` 回车确认）、`onHover`（别名 `onHoverEnter`，指针进入）、`onHoverLeave`（指针离开）、`gestureAction`、`gestureThreshold`
- **浮层与提示**：`for`、`placement`、`anchorAlign`、`gap`、`arrow`、`dismissPolicy`、`backdrop`、`tooltip`、`tooltipDelayMs`
- **无障碍语义**：`a11y.role`、`a11y.label`、`a11y.value`、`a11y.selected`、`a11y.expose`

> ❌ 不存在的属性（严禁使用）：`borderRadius`、`fontSize`、`color`、`backgroundColor`、`margin`、`marginTop`、`boxShadow`、`zIndex`、`cursor`、`onPress`、`onTap`（注意：容器间距用 `spacing`，`gap` 仅用于 `Popup`/`Menu`/`Tooltip` 浮层与锚点的间距）。

---

## 3. 合法内置图标白名单

支持两种写法：
1. **点号枚举（42 个快捷图标，如 `Icon(.save)`）**：
   - **文件与编辑**：`.document`、`.document_add`、`.folder`、`.save`、`.layers`、`.close`、`.check`、`.search`、`.plus`、`.minus`、`.refresh`
   - **导航与窗口**：`.arrow_left`、`.arrow_right`、`.grid`、`.fullscreen`、`.restore`、`.split_horizontal`、`.split_vertical`
   - **媒体与声音**：`.music`、`.play`、`.pause`、`.previous`、`.next`、`.repeat`、`.heart`、`.heart_outline`、`.volume`、`.volume_mute`
   - **系统与硬件**：`.settings`、`.cpu`、`.memory`、`.monitor`、`.brush`、`.activity`、`.clock`、`.sun`、`.moon`、`.wifi`、`.wifi_off`、`.power`、`.battery`、`.error`
2. **主题符号名字符串（对应 `prism-default` 图标主题，如 `Icon("warning")`、`Icon("info")`）**：
   - 除上述名称（下划线改短横线，如 `"arrow-left"`）外，还内置 `"info"`、`"warning"`、`"trash"`、`"terminal"`、`"camera"`、`"chevron"`、`"drop"`、`"rectangle"`、`"sliders"`、`"sparkle"`、`"swap"`、`"layout-bsp"`、`"layout-columns"`。

> 如果需要上述之外的图标，**绝对不要编造 `.home`/`.edit`/`.star`/`.bell`**，请改用清晰的文字按钮！

---

## 4. 合法主题 `@token` 白名单（适配全部内置主题与开放色板）

### 颜色 Token（用于 `background` / `foreground` / `borderColor` / `shadowColor`）
- 文本与前景：`@text`、`@mutedText`、`@onAccent`
- 强调与交互：`@accent`、`@accentSoft`、`@paletteRose`、`@paletteCyan`、`@paletteAmber`、`@hover`、`@hoverSubtle`、`@pressedSubtle`、`@focus`、`@none`（全透明）
- 容器与边线：`@windowTint`、`@panelTint`、`@cardTint`、`@controlTint`、`@surfaceRaised`、`@surfaceWell`、`@surfaceWellBorder`、`@surfaceItem`、`@surfaceItemHover`、`@surfaceItemActive`、`@border`、`@subtleBorder`、`@divider`、`@hairlineDivider`
- 按钮与控件：`@controlPrimary`、`@controlPrimaryHover`、`@controlPrimaryPressed`、`@controlPrimaryText`、`@controlSecondary`、`@controlOutline`、`@controlDisabled`、`@controlDisabledText`、`@controlField`、`@controlDanger`、`@controlDangerHover`、`@controlDangerPressed`、`@controlDangerText`
- 语义反馈（弹窗/通知/状态徽章）：`@feedbackSuccess`、`@successSurface`、`@successBorder`、`@feedbackWarning`、`@warningSurface`、`@warningBorder`、`@feedbackError`、`@dangerSurface`、`@dangerBorder`、`@infoSurface`、`@infoBorder`
- 进度与阴影：`@progressTrack`、`@toggleKnob`、`@shadow`、`@innerShadow`、`@inactiveIndicator`

### 字符串 Token（用于 `fontFamily`）
- 字体族：`@font_ui`（界面正文）、`@font_mono`（代码/等宽）、`@font_serif`（衬线）

### 数值 Token（用于 `font` / `padding` / `cornerRadius` / `width` / `height` / `shadowBlur`）
- 字号：`@font_heading`（20）、`@font_title`（18）、`@font_body`（14）、`@font_caption`（11）、`@status_font`（12）
- 间距与圆角：`@window_padding`（14）、`@card_radius`（10）、`@control_radius`（10）、`@control_state_radius`（8）、`@panel_radius`（12）、`@progress_radius`（3）、`@indicator_radius`（2）
- 阴影：`@panel_shadow_blur`（12）、`@panel_shadow_y`（3）、`@shadow_radius`（20）、`@shadow_offset_y`（4）
- 按钮与指示条：`@button_size`（32）、`@button_padding`（7）、`@primary_button_width`（48）、`@primary_button_height`（44）、`@indicator_height`（4）

---

## 5. 合法枚举、状态触发器与 Motion 名称白名单

- **`align`**：`.start` | `.center` | `.end` | `.stretch`
- **`justify`**：`.start` | `.center` | `.end` | `.spaceBetween`
- **`anchor`**：`.fill` | `.center` | `.left` | `.right` | `.top` | `.bottom`
- **`overflow`**：`.visible` | `.clip`
- **`fontWeight`**：`.thin` | `.light` | `.regular` | `.medium` | `.semibold` | `.bold` | `.black`
- **`fontStyle`**：`.normal` | `.italic` | `.oblique`
- **`textAlign`**：`.start` | `.center` | `.end`
- **`wrap`**：`.none` | `.word` | `.anywhere`
- **`textMotion`**（`Text` 专用）：`.none` | `.numericRoll` | `.crossSlide`
- **`fit`**：`.fill` | `.contain` | `.cover`
- **`sliderPart`**：`.track` | `.fill` | `.thumb`
- **`scrollPart`**：`.track` | `.thumb`
- **`inputShape`**：`.bounds` | `.visible`
- **`placement`**（`Popup` / `Menu` / `Tooltip`）：`.auto` | `.below` | `.above` | `.left` | `.right` | `.center` | `.atCursor`
- **`anchorAlign`**：`.start` | `.center` | `.end`
- **`arrow`**：`.none` | `.notch`
- **`dismissPolicy`**：`.lightDismiss` | `.escapeOnly` | `.manual`
- **`backdrop`**：`.none` | `.dim` | `.blur`
- **`a11y.role`**：`.window` | `.toolbar` | `.button` | `.tab` | `.textbox` | `.list` | `.listitem` | `.toggle` | `.slider` | `.status` | `.dialog` | `.menu` | `.menuitem` | `.heading`
- **`on <trigger>`（共 7 个）**：`hovered`、`pressed`、`focused`、`focusVisible`、`dragging`、`selected`、`disabled`
- **`focusRing { ... }` 合法字段（共 4 个）**：`cornerRadius`、`borderWidth`、`borderColor`、`motion`
- **内置 `motion` 名称（共 11 个，加双引号）**：`"control.feedback"`（按钮/控件最常用）、`"panel.visibility"`、`"highlight.fade"`、`"window.geometry"`、`"group.geometry"`、`"task.open"`、`"task.close"`、`"popup.open"`、`"popup.close"`、`"workspace.switch"`、`"digit.tick"`
- **状态覆写与过渡支持**：凡当前控件允许且带可覆写/可插值标记的外观属性（包括 `background`、`foreground`、`cornerRadius`、`borderWidth`、`borderColor`、`shadowBlur`、`shadowX`、`shadowY`、`shadowSpread`、`shadowColor`、`innerShadowBlur`、`innerShadowY`、`innerShadowColor`、`value`、`opacity`、`translateX/Y`、`scaleX/Y`）均支持 `motion(...)` 过渡（含状态驱动增量补丁触发）；非变换外观属性的 `on <trigger>` 规则可直接挂在 `InteractionTarget` 内部容器/控件上，无需强制外包 `Visual`（变换类 `opacity`/`translateX/Y`/`scaleX/Y` 仍要求 `Visual`）
- **架构禁用项**：**不存在** `@viewport.width` / `@viewport.height`（窗口宽高全部由 Wayland 合成器 BSP 布局统一计算，客户端不允许读取窗口尺寸）
- **合法基础类型（共 7 个 + 列表）**：`string`、`number`、`bool`、`color`、`icon`、`asset`、`ActionRef`、`list<T>`

---

## 6. 合法表达式运算符与内置纯函数白名单

- **运算符**：算术 `+` `-` `*` `/` `%`、比较 `==` `!=` `<` `<=` `>` `>=`、逻辑 `&&` `||` `!`、三元 `cond ? a : b`、字符串插值 `"进度 ${round(state.progress * 100)}%"`
- **内置纯函数（共 11 个，零副作用）**：
  - 数学：`min(a, b)`、`max(a, b)`、`clamp(x, lo, hi)`、`abs(x)`、`round(x)`、`floor(x)`、`ceil(x)`
  - 字符串：`len(str)`（返回字节长度）、`empty(str)`（返回布尔值）、`format(val)` / `format(num, digits)`（固定小数位格式化，0..6 位）
  - 颜色：`alpha(color, opacity)`（对颜色字面量或颜色槽按 `0..1` 缩放透明度，返回新 `color`）
- **列表键表达式**：`for item in state.items key <expr> { ... }` 中的 `key <expr>` 支持任意返回 `number` 或 `string` 的纯表达式（如 `key item.id`、`key item.path`、`key "${item.group}:${item.name}"`）
