# Prism Lumen 语言、包与运行期解耦契约

> 状态：Stage 2.1 定稿（Stage 2.2 开始实施）。遵循 [RELEASE_POLICY.md](RELEASE_POLICY.md) 单一开发契约原则：维持 `format_version = 1`、`runtime_abi = 1`、`PRISM_APP_ABI_V1`，不引入历史兼容双轨。

## 1. 设计目标与硬性边界

1. **人机双友好与低 Token 密度**：消除旧版 `U.`/`C.`/`L.` 噪声、扁平参数透传与手工展开 `*_0..7` 槽位，使典型应用源码行数下降约 70%、LLM Token 消耗下降约 80%，适配小参数本地/局域网模型（如 Qwen）实时生成与理解。
2. **视图与路由彻底解耦**：`.prism` 源码仅声明数据结构（`state`）、交互意图（`actions`）、界面组合（`regions`/`layout`/`component`/`preset`）与语义投影（`a11y.*`）。**DSL 绝不写死后端路由归属**（不绑定 `.so`、OS 服务或 AI Agent）。
3. **不在 DSL 中暴露手工渲染优化指令**：禁止 `batch`/`cache`/`thread` 等底层提示；静态分块、增量依赖图、GPU 隔离缓存候选和并行准备单元全部由编译器静态推导写入 Typed IR。
4. **有界声明式（非图灵完备）**：允许纯表达式、条件分支、Keyed 列表与单步局部视图状态更新（`local` + `set`/`toggle`）；禁止 `while` 循环、递归、任意脚本与副作用。表达式求值步数受静态上限（≤ 64 步）约束。

## 2. 模块、导入与内置 Prelude

- **默认 Prelude**：以下标准控件和基础类型无需显式 `import`：
  - 布局与容器：`Card`、`VStack`、`HStack`、`Grid`、`ScrollView`、`Slot`、`Separator`
  - 内容与视觉：`Text`、`Icon`、`Image`、`Visual`、`Progress`
  - 交互与表单：`InteractionTarget`、`IconButton`、`Toggle`、`Checkbox`、`RadioGroup`、`Radio`、`SegmentGroup`、`Segment`、`Slider`、`TextField`、`TextArea`
  - 浮层：`Popup`、`Menu`、`MenuItem`、`MenuBack`、`Tooltip`
  - 基础类型：`string`、`number`、`bool`、`color`、`icon`、`asset`、`ActionRef`、`list<T>`
- **多文件导入（`use`）**：
  ```prism
  use ./ui/presets { GhostBtn, HoverSurface, IconBtn }
  use ./ui/toolbar as Toolbar
  use Prism.Metrics { ControlGap }
  ```
  - 路径相对于当前文件所在目录解析，禁止越出包根目录（禁止 `..` 逃逸）。
  - 模块依赖图在编译期做 DAG 拓扑排序，循环依赖直接报错拒绝。
  - 跨文件可见符号必须以 `pub` 修饰（`pub struct`、`pub preset`、`pub component`、`pub view`、`pub const`）。

## 3. 顶层声明

### 3.1 数据结构与常量（`struct` / `const`）
```prism
pub struct DocItem {
    id: number
    label: string
    text: string
    dirty: bool
    active: bool
    in_tab_page: bool
}

pub const ControlGap: number = 8
```

### 3.2 应用入口（`app`）与独立快启入口（`preview`）
```prism
app Notepad {
    state {
        title: string = ""
        docs: list<DocItem> = []
        local active_tab: string = "overview"
    }

    actions {
        new_doc()
        select_doc(id: number)
        edit_doc(id: number, text: string)
    }

    regions {
        toolbar: Toolbar.View @critical
        editor:  Editor.View  @critical
        library: Library.View @deferred
    }

    layout {
        Card(material: "window", padding: @window_padding, clip: true) {
            VStack(spacing: 8) {
                Slot(toolbar, height: 76)
                Slot(editor, flex: 1)
            }
        }
    }
}
```
- `preview <Name> { ... }` 保持独立于 `app` 的零依赖快启闭包（延续 [MASTER_PARALLEL_LOADING.md](MASTER_PARALLEL_LOADING.md)）。
- `state` 中标注 `local` 的字段为窗口内 L0 局部视图状态，可通过 `set state.x = <pure_expr>` 或 `toggle state.flag` 在 60 FPS 本地闭环响应，无需唤醒 `.so` 或 AI。

### 3.3 样式/状态/动效复用包（`preset`）
```prism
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
```
- `preset` 在编译期静态合成并共享于 IR 的 `PresetTable` 中，支持单层组合 `use BasePreset { ... }`，禁止循环继承。
- 支持简写：`scale` 同步展开为 `scaleX`/`scaleY`；`motion (a, b): "name"` 展开为多属性 `TransitionSpec`。
- **声明式进出场生命周期姿态（`enter` / `exit`）、重挂身份（`key:`）与布局 FLIP（`motion (layout)` + `sharedKey:`）**：
  - `preset` 与 `Visual` 支持 `enter { ... }` 和 `exit { ... }` 块，声明元素首次挂载（进入）与卸载（退出幽灵帧）的纯视觉变换姿态（合法属性由元数据 `VisualOnlyTransform && Animatable` 决定，如 `opacity`、`scale`、`scaleX`、`scaleY`、`translateX`、`translateY`），且非空 `enter`/`exit` 块**必须显式指定**非空曲线 `motion: "<token>"`。
  - 任意非选项元素支持 `key: <expr>`（`number` / `string` / `bool`），当键值变化时运行期将其视为旧节点退出 + 新节点进入（`Radio` / `Segment` 保留原有选项值 `key:` 语义）。
  - 任意元素及 `preset` 支持布局几何 FLIP：`motion (layout): "<token>"`（典型为 `"group.geometry"`），在离散布局变更或场景切换后自动进行零重排帧间插值（纯位移走 GPU `PushTransform`，尺寸变化走保圆角几何盒形插值并同步 Wayland `SurfaceEffectRegion` 背景模糊区；连续 `behavior` 动画与实时窗口缩放自动让位不叠加回弹）；元素还可声明 `sharedKey: <expr>`（`string` / `number` / `bool`）实现跨容器/跨列表共享身份连续过渡（并自动抑制迁移子树的冗余 `enter`/`exit`）。
  - `Text` 支持原生字形级过渡 `textMotion: .none | .numericRoll | .crossSlide` 并强制双向配对 `motion (text): "<token>"`（`.numericRoll` 自动启用 OpenType `tnum` 等宽数字，仅变动位向上滚轮跳动，零额外节点与布局抖动）。
  - 任意可见节点均支持声明领域无关的表面局部几何导出 `surfaceAnchor: <string expr>`（`Dirty::Composite`，不触发布局重算；向宿主导出节点排版与视觉变换后的 `wl_surface` 局部矩形与圆角，业务模块不直接读取坐标，由宿主与合成器通过 `prism_surface_anchors_v1` 原子双缓冲同步）。
  - 注意：`Visual` 不得包裹交互控件（如 `InteractionTarget`）；交互面板的进出场动画应将 `Visual` 作为无交互背景/装饰节点使用，或置于每个交互项内部。

### 3.4 不可变组件（`component`）与区域视图（`view`）
- `component Name(prop: Type = default, ...) { ... }` 遵循**严格不可变 props 边界**：不可直接读取全局 `state`，必须通过参数传入，支撑后台无锁并行准备与跨实例共享模板。
- `view Name { ... }` 绑定到所属 `app` 的 `regions`，可直接引用 `state.*` 与 `actions.*`，编译器自动提取其读取的 `SlotId` 子集。

## 4. 表达式、控制流、静态资源与语义层

- **字面量与引用**：
  - 主题 Token：`@text`、`@accent`、`@window_padding`（编译期校验 Token 类型）。
  - 枚举字面量：`.clip`、`.center`、`.cover`、`.button`、`.save`（编译为 `uint8_t` 强类型枚举）。
  - 颜色字面量：`#RRGGBB` / `#RRGGBBAA`。
  - 静态资源：`asset("cover.png")` 自动纳入包资源闭包并在编译期校验。
  - 字符串插值：`"● ${doc.label}"`。
- **有界纯表达式**：支持 `!`、`-`、`&&`、`||`、`==`、`!=`、`<`、`<=`、`>`、`>=`、`+`、`-`、`*`、`/`、`cond ? a : b`（客户端禁止读取窗口尺寸，所有窗口几何由 Wayland 合成器 BSP 布局统一计算，使用 `flex`、`ScrollView` 与流式布局自适应）。
- **条件与 Keyed 列表**：
  - `if (<bool_expr>) { ... } else { ... }`
  - `for <item> in <list_expr> [where <bool_expr>] key <key_expr> { ... }`
- **内建 AIOS 语义投影（`a11y.*`）**：
  - 支持 `a11y.role`、`a11y.label`、`a11y.value`、`a11y.selected`、`a11y.expose`。
  - 省略时编译器自动推导：交互控件默认 `expose = true` 并从控件类型推导 `role`、从 `tooltip` / 首子节点文本 / `action` 名称推导 `label`；纯装饰容器默认 `expose = false`。

## 5. 统一包格式、三大运行模式与 Host 五件套契约

### 5.1 精简 `manifest.json`
```json
{
  "format_version": 1,
  "runtime_abi": 1,
  "app_id": "prism_notepad",
  "name": "Notepad",
  "version": "0.1.0",
  "window": { "width": 900, "height": 640 },
  "ui": {
    "entry": "app.prism",
    "preview": "preview.prism",
    "ir_cache": "app.pir"
  },
  "module": "notepad.so",
  "assets": "assets",
  "capabilities": ["work", "file_task", "feedback", "close_defer"]
}
```
- `"module"` 为可选字段：省略时以 **Zero-C++ 模式** 启动（进程内编译 `.prism` → `CompiledPackageIR` 直接上屏，供 AI Agent 实时生成界面与轻应用使用）。
- 开发态按 `ContentLock` 校验源码闭包并支持 `.pir` 缓存与热重载；发布态通过 `prismc pack` 打入只读 `.pack` 容器。

### 5.2 Host 运行期五件套解耦边界（面向 Stage 3 AIOS）
每个 Prism 窗口在 DSL 之外统一暴露 5 个运行期接口，供静态 `.so`、系统服务及 Stage 3 AIOS（纯 C++ `Policy Broker` 硬闸门 + `System AI` + 按需轻量 `App Sub-Agent`）无耦合接入：
1. **`StateStore`**：窗口权威活状态存储，热重载时自动保留并回放。
2. **`SlotBinder`**：IR 局部 `SlotId`/`ActionId` 的 `< 1 µs` 晚绑定映射表，使热路径保持 O(1) 整型查表且 UI 热重载无需重编 `.so`。
3. **`TypedActionStream`**：位于 DSL 之外的运行期事件路由器，实施 L0（本地 `set/toggle` < 1ms）、L1（确定性 `.so`/OS 服务 1–20ms）、L2（异步防抖上报 AI）三级快慢分层。
4. **`SemanticSnapshot`**：从 IR `SemanticNodeDesc` 线性投影的紧凑语义树快照（~300–800 tokens/屏）。
5. **`HotReloadIR`**：Worker 后台编译 + Owner 原子切换 + 类型冲突零副作用回滚。
