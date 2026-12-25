# Lumen（`.prism`）小白语法手册与避坑对照

> 配套技能：`prism-lumen-ui`。所有控件/属性/图标/Token 名称必须先对照 [whitelists.md](whitelists.md)。

---

## 1. 最小可运行 `.prism` 骨架

```prism
app HelloPrism {
    state {
        title: string = "Hello"
        total: number = 0
        enabled: bool = true
        local show_tip: bool = false
    }

    actions {
        add_one()
        set_title(text: string)
    }

    layout {
        Card(material: "window", padding: @window_padding, clip: true,
             a11y.role: .window, a11y.label: "Hello Prism") {
            VStack(spacing: 12) {
                Text(state.title, font: @font_title, foreground: @text)
                InteractionTarget(height: 36, action: actions.add_one(), a11y.label: "Add One") {
                    Visual(cornerRadius: 8, background: @controlTint, align: .center, justify: .center) {
                        Text("Total: ${state.total}", font: @font_body, foreground: @text)
                    }
                }
            }
        }
    }
}
```

---

## 2. 常见写法逐项速查（直接套用）

### 2.1 多文件拆分（`use` + `pub`）
跨文件共享的 `struct` / `preset` / `component` / `view` / `const` 必须加 `pub`：
```prism
// ui/presets.prism
pub const RowGap: number = 8
pub preset GhostBtn {
    cornerRadius: 8
    background: @none
    align: .center
    justify: .center
    on hovered { background: @hover }
    on pressed { background: @accentSoft, scale: 0.95 }
    motion (background, scale): "control.feedback"
    focusRing { cornerRadius: 8, borderWidth: 1.5, borderColor: @accent, motion: "control.feedback" }
}

// app.prism
use ./ui/presets { GhostBtn, RowGap }
use ./ui/toolbar as Toolbar
```
- 路径必须相对当前文件（`./...`），**禁止 `..` 逃逸包根目录**，禁止循环依赖。
- `component` **不能直接读全局 `state.*`**，只能用参数传入；`view` 可以直接读 `state.*` 和 `actions.*`。
- **进出场姿态（`enter` / `exit`）、重挂 `key:` 与布局 FLIP（`motion (layout)` / `sharedKey:`）**：`preset` 与 `Visual` 支持 `enter { opacity: 0, translateY: 12, motion: "popup.open" }` / `exit { opacity: 0, scale: 0.96, motion: "popup.close" }`（仅允许纯视觉变换属性，且非空块必须显式声明 `motion:`）；任意非 `Radio`/`Segment` 元素可传 `key: <expr>` 触发重挂进出场；任意元素或 `preset` 可声明 `motion (layout): "group.geometry"` 在增删/重排时自动执行布局 FLIP 平滑让位，并可加 `sharedKey: <expr>` 实现跨列表/跨容器无缝迁移（`Visual` 不可包裹交互控件）。

### 2.2 区域拆分（`regions` + `Slot`）
```prism
app Notepad {
    regions {
        toolbar: Toolbar.View @critical
        editor:  Editor.View  @critical
        library: Library.View @deferred
    }
    layout {
        Card(material: "window", padding: @window_padding, clip: true) {
            VStack(spacing: 8) {
                Slot(toolbar, height: 48)
                Slot(editor, flex: 1)
            }
        }
    }
}
```
- 合法阶段标记只有 `@critical`（首屏必需）和 `@deferred`（首帧后延迟准备）。

### 2.3 条件与三元表达式
```prism
if (!state.compact_mode) {
    HStack(spacing: 12) { ... }
} else {
    VStack(spacing: 8) { ... }
}

Text(state.enabled ? "Running" : "Paused",
     font: @font_body,
     foreground: state.enabled ? @text : @mutedText)
```
- 支持运算符：`!`、`-`、`&&`、`||`、`==`、`!=`、`<`、`<=`、`>`、`>=`、`+`、`-`、`*`、`/`、`%`、`cond ? a : b`、字符串插值 `"${expr}"`。
- 支持 11 个零副作用纯内置函数：`min(a, b)`、`max(a, b)`、`clamp(x, lo, hi)`、`abs(x)`、`round(x)`、`floor(x)`、`ceil(x)`、`len(str)`、`empty(str)`、`format(val[, digits])`、`alpha(color, opacity)`。
- 不支持 `while`、递归、自定义函数或任意脚本语句；**也不支持** `@viewport.width` / `@viewport.height`（窗口宽高由 Wayland 合成器 BSP 布局统一控制，客户端不可读取）。

### 2.4 列表循环（必须带 `key`）
```prism
for item in state.items key item.id {
    InteractionTarget(action: actions.select_item(item.id),
                      a11y.role: .listitem, a11y.label: item.label,
                      a11y.selected: item.active) {
        Text(item.label, font: @font_body, foreground: @text)
    }
}
```
- 带过滤条件写法：`for item in state.items where item.visible key item.id { ... }`；`key <expr>` 支持任意返回 `number` 或 `string` 的纯表达式（如 `key item.slug`、`key "${item.group}:${item.id}"`）。
- 独立事件槽位：`action`（点击）、`onEdit`（文本实时编辑）、`onChange`（拖动/连续预览）、`onCommit`（松手确认 / `TextField` 回车提交）、`onHover`（别名 `onHoverEnter`）、`onHoverLeave` 互不覆盖，可在同一控件上同时声明。

### 2.5 `Slider`（必须包含 3 个 `sliderPart` `Visual`）
```prism
Slider(value: state.progress, minimum: 0, maximum: 1,
       onChange: actions.preview_seek(),
       onCommit: actions.commit_seek(),
       height: 20, a11y.label: "Progress") {
    Visual(sliderPart: .track, height: 4, cornerRadius: 2, background: @controlTint)
    Visual(sliderPart: .fill, height: 4, cornerRadius: 2, background: @accent)
    Visual(sliderPart: .thumb, width: 12, height: 12, cornerRadius: 6, background: @text)
}
```

### 2.6 `Image` 与 `VideoSurface`
```prism
// 对应包内 assets/cover_1.png，绝不写 "assets/cover_1.png"
Image(asset("cover_1.png"), width: 120, height: 120, fit: .cover)

// 零拷贝视频流，传入后端发布的 stream_id 字符串
Card(flex: 1, cornerRadius: 12, clip: true, material: "card") {
    VideoSurface(stream: state.stream_id, fit: .contain, flex: 1)
}
```

### 2.7 快启预览文件（`preview.prism`）
用于窗口首帧秒开占位，不依赖外部模块与后端状态：
```prism
app MyAppPreview {
    layout {
        Card(material: "window", padding: @window_padding, align: .center, justify: .center) {
            VStack(spacing: 8, align: .center) {
                Icon(.settings, width: 32, height: 32, foreground: @accent)
                Text("Loading…", font: @font_body, foreground: @mutedText)
            }
        }
    }
}
```

---

## 3. 报错速查对照表

| 报错特征 / 症状 | 原因 | 立即修正方式 |
| :--- | :--- | :--- |
| `Unexpected token inside app block: 'body'` / `'view'` | 写错了主块名 | 改为 `layout { ... }` |
| `Unknown type 'int'` / `'float'` / `'boolean'` | 用了 C++/JS 类型名 | 改为 `number` / `bool` |
| `redeclaration of 'Count'`（编译 C++ 时） | `state` 或 `actions` 起了名字 `count` | 改为 `total` / `value` / `item_count` |
| `Expected 'key' in for loop` | `for` 里写了逗号或 `key:` | 改为 `for x in state.items key x.id { ... }` |
| 运行时图片空白 / 找不到资产 | 写了 `asset("assets/a.png")` | 改为 `asset("a.png")` |
| `Slider` 编译或渲染异常 | 缺少 3 个 `sliderPart` 子节点 | 补齐 `.track`、`.fill`、`.thumb` 三个 `Visual` |
| 过渡动画不生效 | 把 `scale`/`translate`/`opacity` 挂在非 `Visual` 节点，或把 `background` 过渡挂在不支持该属性的叶节点上 | 变换类挂 `Visual`；`background`/`cornerRadius`/`borderWidth`/`borderColor` 可挂任意允许该属性的容器或 `Visual` |
| `Unknown icon '...'` | 编造了内置表外的图标名 | 查 [whitelists.md](whitelists.md) 第 3 节 42 个合法图标 |
