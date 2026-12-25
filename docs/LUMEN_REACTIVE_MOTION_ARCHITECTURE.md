# Project Prism 下一代架构设计：Lumen 数学求值响应式属性联动与统一动画系统

> **设计目标**：彻底终结「每加一种新动效就往 `Scene` C++ 事件循环里堆一套特化结构体与 `if` 分支」的演进模式。将 Lumen 升级为**纯声明式、可静态求值、信号驱动的响应式 UI 与动效语言**，在保证 OS 级 60–120Hz 零分配性能、防振荡数学完备性与 AI 原生可生成/可验证性的前提下，让 Dock 波浪、滚动视差、磁吸、列表重排、窗口最小化/展开转场全部退化为统一的「**信号 → 数学求值 → 属性目标 → 统一 Transition 运动引擎**」数据流。

---

## 1. 现状架构诊断：为什么现有设计必然撞墙

通过对现行 `prism/lumen/`、`prism/ir/`、`prism/runtime/`、`prism/animation/` 的逐层审计，当前系统存在 **5 个根本性结构割裂**：

| 割裂维度 | 现状实现 | 架构后果 |
| :--- | :--- | :--- |
| **1. 动画引擎五分天下** | `Scene::AnimationState` 并存 5 套独立子系统：`tracks`（标量/颜色过渡）、`state_values`（`on hovered`）、`text_transitions`（文本滚动）、`exit_ghosts`（进出场）、`magnify_waves`（Dock 波浪） | 每新增一种交互（视差、磁吸、列表重排、共享元素飞入）都必须改 `Scene` 结构体与 `MoveInputPointer` 分支，核心引擎迅速膨胀腐化 |
| **2. 表达式 VM 盲区** | `ExprOpCode`（[compiled_package_ir.hpp](file:///home/ss/project/prism-workspace/prism/include/prism/ir/compiled_package_ir.hpp)）仅能读 `LoadSlot`（业务 state）和 `LoadItemField`（列表行），看不到任何 UI 运行时信号（指针坐标、悬停态、节点静止几何、滚动偏移、列表索引/邻居） | 业务层与视觉层无法解耦：要么污染业务 struct，要么被迫把数学公式写死在 C++ 引擎里 |
| **3. 数学原语匮乏** | `BuiltinFn`（[builtin_expr_p.hpp](file:///home/ss/project/prism-workspace/prism/lumen/builtin_expr_p.hpp)）只有 `min/max/clamp/abs/round/floor/ceil` | 无法在 DSL 中表达余弦波、高斯衰减、平滑阶跃、线性插值、阻尼映射等连续物理动效 |
| **4. 缺少双边/父子/列表关系互联** | `for` 循环无 `index/count` 上下文，容器与子项、兄弟节点之间无法通过作用域/具名引用共享响应式信号，也无独立的「可复用动效行为单元」 | 无法把「轴向波浪」「磁吸」「联动高亮」沉淀成独立 `.prism` 动效组件或行为库 |
| **5. 求值层与渲染层运行期割裂** | `ExprVm` 位于 `prism/lumen/`（含 `std::string`/`std::variant` 堆对象，仅在业务 state 变更时运行），`Scene` 位于 `prism/runtime/`（处理 60–120Hz 指针与 VSync） | `Scene` 无法在热路径直接执行 PIR 数学表达式，倒逼高频交互只能硬编码 C++ |

---

## 2. 总体 OS 架构蓝图：统一信号—求值—过渡管线

核心思想：**引擎只负责三件通用原语——「采集物理信号」、「零分配求值数学 DAG」、「驱动属性与几何帧间运动」；所有具体动效形态 100% 归 Lumen DSL 与独立动效模块声明。**

```mermaid
flowchart LR
    subgraph InputLayer["1. 信号源层 (OS / Scene 只读发布)"]
        S1["Pointer 信号 (x, y, inside, pressed)"]
        S2["Geometry 信号 (restCenter, restSize, bounds)"]
        S3["Scroll & Viewport 信号 (scrollY, progress, size)"]
        S4["List & State 信号 (index, count, model slots)"]
    end

    subgraph ReactiveGraph["2. 响应式求值图 (Scene 内零分配标量 VM)"]
        E1["Channel 通道 (受控阻尼信号: smooth / spring)"]
        E2["Pure Math DAG (cos, smoothstep, lerp, clamp...)"]
        E3["Layout-Phase / Paint-Phase 静态分层校验"]
    end

    subgraph MotionCore["3. 统一 Transition 运动引擎"]
        T1["Property Transition (任意标量/颜色/布局属性变化自动插值)"]
        T2["Geometry FLIP Transition (列表重排/跨容器共享元素位形插值)"]
        T3["Lifecycle Transition (enter / exit 挂载与卸载连续速度接管)"]
    end

    subgraph Compositor["4. 渲染与合成输出"]
        R1["LayoutWork + DisplayList"]
        R2["SurfaceEffectRegion (Dual-Kawase 毛玻璃同频)"]
        R3["Skia + lunasvg (物理像素自适应光栅)"]
    end

    S1 --> E1
    S2 --> E2
    S3 --> E1
    S4 --> E2
    E1 --> E2
    E2 --> E3
    E3 --> T1
    E3 --> T2
    E3 --> T3
    T1 --> R1
    T2 --> R1
    T3 --> R1
    R1 --> R2
    R1 --> R3
```

---

## 3. Lumen 语言系统升级设计

### 3.1 引入一等「响应式行为单元 (`behavior`)」与独立动效文件

不再往控件语法里堆 `magnify { ... }` 这种特化关键字，而是引入通用可组合的 **`behavior`** 声明（可放在独立 `.prism` 动效库文件如 `std/motion/wave.prism`，通过既有 `use` 机制导入）：

- **`behavior`** 本质上是「**挂在容器或节点上的纯数学信号转换器 + 属性响应器**」；
- 可声明内部**受控阻尼通道 (`channel`)**（由系统 `MotionPack` 弹簧/曲线驱动，零业务状态污染）；
- 可通过 **`provides`** 向子树/列表子项广播只读计算信号（解决父容器与列表子项的双边互联）；
- 可通过 **`bind` / `effect`** 向目标节点或子项写入标准属性目标值（`layoutScale`、`scale`、`translateY`、`opacity`、`width` 等）。

#### 示例 1：用纯 Lumen 重写 macOS Dock 波浪（彻底替代 `scene_magnify.cpp`！）

```prism
// std/motion/axis_wave.prism — 独立可复用动效行为文件（零 C++ 特化代码）
pub behavior AxisWave(
    peakScale: number = 1.50,
    peakLift: number = 10.0,
    radius: number = 108.0,
    motion: string = "control.magnify",
) on HStack | VStack {
    // 1. 声明容器级只读信号依赖（由 Scene 自动维护静止坐标系 rest-space，免疫振荡！）
    //    self.pointer.inside / self.pointer.restAxis 属于 Rest-Space 信号
    channel engage: number = self.pointer.inside ? 1.0 : 0.0
        using motion

    channel focal: number = self.pointer.restAxis
        using follow(motion, ratio: 0.30, damping: 0.96)
        snapOnEnter: self.pointer.inside

    // 2. 针对每个非分隔线子项（item 上下文自动提供 restCenter / restMain / index / count）
    for child in self.children where child.restMain > 4 {
        let dist = abs(child.restCenter - focal)
        let weight = dist < radius ? 0.5 * (1.0 + cos(PI * dist / radius)) : 0.0
        let eLayout = clamp(engage, 0.0, 1.15)
        let eVisual = clamp(engage, -0.06, 1.15)

        // 3. 纯声明式驱动标准属性，引擎自动完成布局/毛玻璃/渲染同步
        child.layoutMainScale = 1.0 + (peakScale - 1.0) * weight * eLayout
        child.scale           = 1.0 + (peakScale - 1.0) * weight * eVisual
        child.translateY      = -peakLift * weight * eVisual
        child.originX         = 0.5
        child.originY         = 1.0
    }
}
```

而在 `prism-dock/ui/dock.prism` 里，使用方式干净到只有一行：

```prism
use prism::motion::AxisWave

HStack(fitWidth: true, height: @dock_slot_height, align: .center, spacing: @dock_spacing) {
    attach AxisWave(peakScale: 1.50, peakLift: 10, radius: 108, motion: "control.magnify")
    for entry in state.pinned_apps key entry.app_id { ... }
}
```

#### 示例 2：同一套机制直接实现其他 OS 级动效（零 C++ 新增！）

```prism
// A. 磁吸按钮（光标靠近按钮中心产生柔和磁吸偏移）
pub behavior MagneticPull(strength: number = 0.22, motion: string = "control.feedback") on InteractionTarget {
    channel dx: number = self.pointer.inside ? (self.pointer.localX - self.restWidth * 0.5) * strength : 0.0
        using motion
    channel dy: number = self.pointer.inside ? (self.pointer.localY - self.restHeight * 0.5) * strength : 0.0
        using motion
    self.translateX = dx
    self.translateY = dy
}

// B. 滚动视差（ScrollView 子项按视口进度联动缩放与位移）
pub behavior ScrollParallax(depth: number = 0.18) on Card {
    let p = clamp(self.viewportProgressY, -1.0, 1.0)
    self.translateY = p * self.restHeight * depth
    self.opacity    = smoothstep(1.0, 0.2, abs(p))
}

// C. 列表重排 & 共享元素帧间位形过渡（FLIP Transition）
for entry in state.pinned_apps index i count n key entry.app_id {
    InteractionTarget(...) {
        transition layout: "group.geometry"   // 帧间 bounds 变化自动 FLIP 插值！
        transition enter { opacity: 0 scale: 0.75 translateY: 12 motion: "task.open" }
        transition exit  { opacity: 0 scale: 0.75 translateY: 12 motion: "task.close" }
    }
}
```

### 3.2 Lumen 语言层 4 项关键增强

1. **纯数学内建函数库扩展**（编译期常量折叠 + 零分配标量执行）：
   - 新增：`sin`, `cos`, `tan`, `sqrt`, `pow`, `exp`, `lerp(a, b, t)`, `smoothstep(e0, e1, x)`, `remap(x, a0, a1, b0, b1)`, `sign`；
   - 常量：`PI`, `TAU`；
   - 全部保证 `NaN/Inf` 防护与 O(1) 执行时间。
2. **列表与层级关系上下文**：
   - `for entry in list index i count n key ...` 原生暴露 `index` / `count`；
   - 容器内 `self`（自身信号）、`parent`（父级公开信号）、`child`（行为作用的子节点）和 `ref: "name"`（同视图具名节点双边信号引用，编译期静态校验引用存在性与无环性）。
3. **双边属性注册与响应式回调边界（OS 安全分层）**：
   - **视觉—视觉联动（高频 60–120Hz，纯 Scene 内闭环）**：通过 `channel` + `let` + `behavior` 完成，**严禁调用业务 `.so` 回调**，零跨进程/ABI 开销。
   - **视觉—业务事件回调（低频语义阈值，事件驱动）**：通过 `watch` 边缘触发器（例如 `watch engage > 0.95 -> actions.on_dock_expanded()` 或 `watch self.scrollProgress > 0.5 -> actions.load_more()`），只在**布尔条件跨越边界时触发一次 Action**，防止 120Hz 回调洪峰打穿业务模块。
4. **编译期反馈环静态禁止（反振荡类型系统）**：
   - 将信号严格区分为两个静态阶段域：
     - **`Rest` 域信号**：`restCenter`, `restSize`, `restAxis`（基于未形变测量结果，不受布局动画影响）；
     - **`Live` 域信号**：`bounds`, `liveX`, `liveWidth`（布局结果）。
   - **编译期铁律**：凡是写入 `Dirty::Layout` 属性（如 `width`、`height`、`spacing`、`layoutMainScale`）的响应式表达式，**只允许依赖 `Rest` 域信号与 `state` / `channel`**，若直接依赖自身或祖先的 `Live` 布局 `bounds`，编译器直接报错 `CycleError: layout-affecting reactive property cannot depend on live layout bounds`。
   - 这从语言类型系统层面**永久消灭了 60Hz 布局—命中振荡死循环**！

---

## 4. 统一动画与 Transition 帧间运动系统架构

### 4.1 彻底收敛 5 套旧动画机制为 2 个正交引擎

```mermaid
flowchart TD
    subgraph UnifiedMotion["Scene::MotionEngine (单一真相源)"]
        A["1. ReactiveSignalGraph<br/>管理 Signal -> Channel(Spring/Timing) -> PureScalarVM -> PropertyTarget"]
        B["2. UnifiedTransitionEngine<br/>管理一切帧间变化：Property Track / Layout FLIP / Enter-Exit Ghost"]
    end

    Old1["旧 state_values (on hovered)"] -.->|"统一为 pointer.hovered 信号表达式"| A
    Old2["旧 magnify_waves (scene_magnify.cpp)"] -.->|"删除 C++，退化为 AxisWave behavior"| A
    Old3["旧 tracks (标量/颜色/布局)"] -.->|"合并为 Property Track"| B
    Old4["旧 exit_ghosts (enter/exit)"] -.->|"合并为 Lifecycle Transition"| B
    Old5["新能力: 列表重排 / 跨容器飞入 / 最小化"] -.->|"Layout FLIP & SharedKey Transition"| B
```

### 4.2 双层 Expression VM 设计（冷路径 vs 热路径解耦）

| 维度 | **冷路径 VM (`prism/lumen/runtime_expr_vm.cpp`)** | **热路径标量 VM (`prism/runtime/reactive_vm.cpp`)** |
| :--- | :--- | :--- |
| **执行时机** | 仅在业务 `StateStore` 变更、列表增删、主题切换时触发 | 指针移动、滚动、VSync 动画采样（60–120Hz） |
| **值类型** | `string`、`list`、`struct`、`Gradient`、`ActionCall`、`Color` | 纯 `double`（固定栈 `double stack[32]`，**0 字节堆分配**） |
| **输入源** | `Slot`、`ItemField`、`ThemeToken` | `SignalId`（指针/几何/滚动/通道/邻居信号，O(1) 寄存器读取） |
| **执行预算** | `<= 64 ops` | 编译期拓扑排序，`<= 64 ops`，单次节点求值 `< 80 ns` |
| **安全边界** | 无循环、无递归、强类型 | 无循环、无递归、自动 `isfinite` 清洗、编译期无环证明 |

### 4.3 通用 `Transition` 帧间运动系统（含 FLIP 几何插值）

除了属性级 `motion (prop): "..."` 之外，在引擎核心引入 **帧间几何过渡（FLIP Engine）**：

1. **First（记录旧帧几何）**：在每次 `LayoutWork` 之前，对所有声明了 `transition layout: "..."` 或带有 `sharedKey` 的节点，记录其上一帧视觉矩形 `prev_rect`（含尚未完成的残余 FLIP 偏移，确保连续打断时**位置与速度 $C^1$ 连续**！）。
2. **Last（执行新帧布局）**：正常跑完 `LayoutWork`，得到目标矩形 `next_rect`。
3. **Invert & Play（纯渲染层反向补偿并按弹簧归零）**：
   - 若 `prev_rect != next_rect`：不反复触发布局重排，直接启动 4 条轻量通道 `(dx, dy, sx, sy)` 从 `(prev.x - next.x, prev.y - next.y, prev.w / next.w, prev.h / next.h)` 按注册的弹簧曲线归零到 `(0, 0, 1, 1)`，叠加到 `RenderNode::presentation`！
   - **天然能力**：
     - 列表新增/删除/排序时，其余条目丝滑滑动让位（0 业务代码）；
     - 未来 Dock 图标拖拽排序、应用窗口最小化飞入 Dock 图标（通过 `sharedKey: app_id` 跨层/跨容器锚定目标矩形）、工作区缩略图展开到全屏，全部复用同一套 FLIP 过渡管线！

### 4.4 OS 性能与静默功耗不变式

- **0% 静默休眠（Idle Zero-Tick）**：`MotionEngine::HasActiveWork()` 仅在至少一个 `Channel`、`PropertyTrack` 或 `FlipTrack` 处于 `Running` 状态时返回 `true`。鼠标静止且弹簧收敛后，立即停止 VSync 唤醒，CPU/GPU 功耗归零。
- **按需标脏（Minimal Dirty Fanout）**：
  - 仅写入 `scale / translate / opacity / background` 的 `behavior` → 只标 `Dirty::Paint`（跳过 `LayoutWork` 与 `SurfaceEffects`）；
  - 写入 `width / height / spacing / layoutMainScale` 的 `behavior` → 精准标 `Dirty::Layout | Dirty::Paint | Dirty::Composite`，同步刷新 `prism-wm` Dual-Kawase 毛玻璃区域与 Wayland 输入区。
- **确定性内存上界**：每个节点通道数、单容器最大表达式节点数、全场景活跃轨道数均在编译期/PIR 加载期受有界契约约束，防止恶意或异常第三方应用通过动效耗尽内存。

---

## 5. AI 原生 OS 协同优化（Lumen + PIR + `prism-mcp`）

Project Prism 是面向 AI 时代设计的操作系统。这套纯数学、强类型、无脚本运行时的响应式动效体系，与 AI 能力的结合具有天然代差优势：

1. **AI 安全生成任意交互动效（Zero-Sandbox-Escape, Zero-Hang）**
   - 传统方案里，AI 写 JS/QML/C++ 动效极易写出死循环、内存泄漏、布局震荡或越界崩溃。
   - 在 Prism 的新体系下，AI 只需生成声明式 `behavior` + 数学表达式，经 `prismc` 编译期验证：
     - **静态终止性**（有界 DAG，必然在微秒内完成）；
     - **静态反振荡**（`Rest` 域 / `Live` 域类型隔离）；
     - **静态物理边界**（缩放/位移/阻尼合法区间校验）；
     - **减动效自动遵从**（`reducedMotion` 开启时引擎统一将所有 `channel` / `transition` 置为瞬时，AI 无需手工写无障碍分支）。
2. **`prism-mcp` 暴露结构化「响应式动效图谱」**
   - 扩展 `prism_lumen_validate`（[mcp_provider.cpp](file:///home/ss/project/prism-workspace/prism/lumen/mcp_provider.cpp)）与 `prism_inspect`：
     - **静态导出**：输出 `ReactiveGraphDto`（信号源列表、表达式依赖边、影响脏域 `Paint/Layout/Composite`、静态估算单帧微秒开销）；
     - **动态探针**：AI 可通过 MCP 采样任意节点的 `Channel` 实时值/速度、当前活跃 `Transition` 轨道及 `FLIP` 残差，自动诊断「卡顿、过冲裁剪、未收敛、帧率掉帧」。
3. **语义化动效库作为 AI 的「物理词汇表」**
   - 系统预置标准 `prism::motion` 行为库（`AxisWave`、`MagneticPull`、`ScrollParallax`、`ListFlip`、`SharedMorph`）与语义曲线库（`control.feedback`、`control.magnify`、`group.geometry`、`popup.open`），AI 组装高质量 OS 级交互时直接组合调用，不需要每次从零推导三角函数，也能在需要定制时无缝写出自定义数学公式。
4. **为后期 AI 自适应动效铺路**
   - 因为所有物理曲线全部由外部 `motion.prism` 数据驱动且运行时通道可无损重定向，未来系统 AI 代理可根据设备供电状态（Pi 低电模式 / 高刷外接屏）、用户操作节奏（高频快扫 vs 精细拖拽）动态热切换或微调动效阻尼参数，无需重启任何应用。

---

## 6. 现有代码清理与分阶段演进路线

遵循项目 `AGENTS.md` 的**预发布单一契约原则**（不留历史兼容层、不盲目升版本号、生产者/消费者/资源一起迁移）：

| 阶段 | 核心交付 | 验收与退出标准 |
| :--- | :--- | :--- |
| **Stage 1：数学原语 + 标量响应式 VM 底座** | ① 扩展 `BuiltinFn` 数学函数（`cos/sin/pow/exp/sqrt/lerp/smoothstep/remap`）与 `PI/TAU`；<br/>② 在 `prism/runtime/` 实现零分配 `ReactiveScalarVm` 与 `SignalTable`（支持 `Rest` 域与 `Live` 域隔离）；<br/>③ `Scene` 统一发布指针、静止几何、滚动、列表索引只读信号 | 双架构零警告编译；单节点求值零堆分配；编译期 `Live -> Layout` 循环拦截验证通过 |
| **Stage 2：Lumen `behavior` + `channel` + `watch` 语法与编译链** | ① Lexer/Parser/AST/Lowerer/PIR 支持 `behavior`、`channel ... using ...`、`attach`、`for ... index i count n`、`watch` 边缘回调；<br/>② 扩展 `prism_lumen_validate` 输出 `ReactiveGraphDto` 给 AI/MCP | `prismc` 编译零错；静态无环校验与步数上限校验生效；MCP 正确输出图谱 JSON |
| **Stage 3：用 `AxisWave` 行为彻底替换并删除 `scene_magnify.cpp`** | ① 编写标准库 `AxisWave` 行为（纯 Lumen 声明）；<br/>② 迁移 `prism-dock` 到 `attach AxisWave(...)`；<br/>③ **彻底删除** `magnify_spec.hpp`、`scene_magnify.cpp`、`Keyword::Magnify` 与 `MagnifyDesc` | 实机 Dock 效果与 60fps 性能完全持平甚至更顺滑；C++ 运行时零特化波浪代码 |
| **Stage 4：统一 `Transition` 与布局 FLIP 引擎** | ① 合并 `tracks` / `state_values` / `exit_ghosts` 到统一 `MotionEngine`；<br/>② 实现 `transition layout` 与 `sharedKey` FLIP 帧间位形插值（用于列表增删排序、Dock 动态增减运行应用图标平滑让位）；<br/>③ 为后续窗口最小化/展开特效预留跨层 `sharedKey` 锚点协议 | Dock 新增/关闭运行中应用时，其余图标与毛玻璃胶囊丝滑 FLIP 滑动，无跳变 |

---

## 7. 待你拍板的关键设计决策

在进入 Stage 1 编码之前，有 **3 个顶层语言与架构决策** 需要你确认：

1. **动效行为的语法承载形式**：
   - **推荐方案 A（独立 `behavior` 声明 + `attach` 挂载）**：如上文 `pub behavior AxisWave(...) on HStack | VStack` + 容器内 `attach AxisWave(...)`。优点是行为可独立成文件、跨组件跨应用复用、与普通 UI `component` 语义清晰分离、AI 检索和组合极其明确。
   - **备选方案 B（直接把 `channel` 和数学绑定写在普通 `component` / 节点块内，不引入 `behavior` 关键字）**：语法关键字更少，但复用到不同容器时必须包一层 Wrapper 组件，容易破坏 `HStack`/`VStack` 直接子项的布局结构。
2. **是否立刻在 Stage 3 删除刚合入的 `magnify` 特化原语**：
   - **推荐**：遵循「预发布单一契约」原则，Stage 3 `AxisWave` 真机验证通过后，**直接删除** `Keyword::Magnify` / `MagnifyDesc` / `scene_magnify.cpp`，绝不保留两套并存的波浪实现。
3. **跨节点引用的范围边界**：
   - **推荐**：先支持 **父容器 ↔ 直接子项（`self` / `parent` / `child` / `index` / `count`）** 以及 **同一视图内具名 `ref` 兄弟信号**；跨进程/跨窗口（如窗口最小化飞入 Dock 图标）则走单独的 `wm` 合成器锚点协议，不把跨进程同步耦合进单进程 `Scene` 信号图。
