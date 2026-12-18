# Prism 渲染反哺型 Typed UI IR（`.pir`）契约

> 状态：Stage 2.1 定稿（Stage 2.2 编译器产出，Stage 2.3 接入运行期渲染管线）。对应头文件：`prism/include/prism/ir/compiled_package_ir.hpp`。

## 1. 设计目标

直接针对 Stage 1 在 Pi 4B（V3D 4.2.14.0）上测得的三大 CPU 热点，用编译期静态分析信息反哺运行期渲染与增量更新：

| Stage 1 实测热点 | 根因 | Typed UI IR 反哺机制 |
| --- | --- | --- |
| 2049 节点 `Paint` **140.39 ms**（75.1%） | `DisplayListBuilder` 每帧递归全树并逐节点发布多层细碎 `PaintContent` | `StaticPaintChunk` 提升 + 未脏 Chunk **O(1) 跳过** + 消除非动画节点冗余 Scope |
| Skia `PaintLayerCache` 真实负载 **0 hit**（微基准可降 GPU `glFinish` 59.6%） | 缺少稳定、纯净、粗粒度的子树 `PaintContent` 边界 | 编译期自动推导 `CacheEligibility::SubtreeBoundary`（不依赖 DSL 手工提示） |
| 4096 节点 `Commit` **134.64 ms** & `toolbar.prism` 编译 **18.1 ms / 217 KiB** | 字符串 `SetBinding` 全树校验、无 Keyed 列表局部 Diff、展开后海量重复堆节点 | 紧凑连续 Arena、整型 `SlotId` + `SlotDepTable` 分级失效、`PresetTable` 共享与 `KeyedListDesc` |

## 2. `CompiledPackageIR` 扁平 Arena 结构

`CompiledPackageIR` 为完全不可变、无指针、连续索引的扁平数据结构，支持进程内跨窗口零拷贝共享与二进制 `.pir` 持久化：

1. **头部与校验**：
   - `magic = 0x52495050`（`"PPIR"`）、`format_version = 1`
   - `app_id`、入口类型（`App` / `Preview` / `Theme` / `Motion`）、完整源码与资源闭包的 `ContentDigest`（SHA-256）
2. **共享只读池**：
   - `string_pool`：去重字符串缓冲（所有字符串以 `(offset, length)` 引用）
   - `presets`（`PresetDesc`）：编译期合成的样式属性 + `StateRule` + `TransitionSpec` + 可选 `FocusRing` 共享表
   - `assets`（`AssetDesc`）：经编译期校验的静态图片/资源闭包清单
   - `expr_bytecode`（`ExprOp`）：有界纯表达式字节码（每段表达式记录静态 `max_stack` 与 `step_count ≤ 64`）
3. **强类型状态、动作与反向依赖图**：
   - `struct_layouts`（`StructLayoutDesc` + `StructFieldDesc`）：供 `list<Struct>` 零拷贝编解码与 `SlotBinder` 类型校验
   - `slots`（`SlotDesc`）：IR 局部密集编号 `SlotId`（含名称、类型、是否 `local`、默认值与 `struct_layout_id`）
   - `slot_deps`（`SlotDepEdge`）：按 `SlotId` 排序的反向依赖边，记录 `(slot_id, template_node, binding_index, chunk_id, ImpactFlags)`
   - `actions`（`ActionDesc`）：IR 局部密集编号 `ActionId`（含名称与参数列表）
4. **模板树、控制流与分块表**：
   - `regions`（`RegionDesc`）：`id`、`root_node`、`phase`（`Critical` / `Deferred`）
   - `nodes`（`TemplateNode`）：前序扁平数组，以 `uint32_t` 索引维护 `parent`/`first_child`/`next_sibling`、静态属性切片、动态绑定切片、`preset_id`、`chunk_id` 与 `Purity`
   - `static_props`（`PropAssign`）：编译期已解析的静态强类型属性（枚举/数值/布尔/颜色/字符串/ThemeToken/Asset/Icon）
   - `dyn_bindings`（`DynamicBinding`）：动态属性求值切片与精确 `ImpactFlags`
   - `conditionals`（`ConditionalDesc`）与 `keyed_lists`（`KeyedListDesc`）：条件挂载与 Keyed 列表模板范围、谓词和 Key 表达式
   - `local_mutations`（`LocalMutationDesc`）：L0 本地 `set` / `toggle` 指令描述
   - `chunks`（`ChunkDesc`）：编译期自动划分的绘制块与缓存候选表
5. **AIOS 语义模板**：
   - `semantic_nodes`（`SemanticNodeDesc`）：仅收录 `a11y.expose == true` 的节点模板索引、`A11yRole`、`label`/`value` 静态或动态绑定及关联 `ActionId`

## 3. 编译期静态推导规则

### 3.1 纯度传播（`Purity`）
自底向上对每个 `TemplateNode` 计算：
- `PureStatic`：自身及全部后代无 `SlotId`、无 `@viewport`、无 `@theme`、无交互状态规则、无动画。
- `ThemeOnly`：仅依赖 `@theme` Token（常规帧恒静，仅主题切换时整块重建）。
- `InteractiveOnly`：仅依赖节点局部 `hovered`/`pressed`/`focusVisible`/`dragging`。
- `Dynamic`：依赖 ≥ 1 个 `SlotId` 或 `@viewport`。

### 3.2 `ImpactFlags` 精确分级
按目标属性自动推导失效级别：
- `PaintOnly`：`background`、`foreground`、`borderColor`、`shadowColor`、`opacity`、`scaleX/Y`、`translateX/Y`、以及固定尺寸节点上的 `text`/`icon`/`value`。
- `LocalLayout`：封闭固定尺寸容器内的 `text`/`padding`/`spacing` 变更。
- `FullLayout`：`visible`、`width`、`height`、`flex`、条件分支与 Keyed 列表增删。
- `InputGeometry`：`enabled`、`action`、`visible`、`inputShape`、`selectedKey`。
- `SemanticOnly`：`a11y.label`、`a11y.value`、`a11y.selected`。

### 3.3 `StaticPaintChunk` 与 `CacheEligibility` 自动推导
满足以下全部静态条件的子树由编译器自动标记为 `CacheEligibility::SubtreeBoundary`：
1. `!has_backdrop`（不含 `backdropBlur`，严格遵守 [RETAINED_PAINT_DESIGN.md](RETAINED_PAINT_DESIGN.md) 隔离前提）；
2. 子树内不含实时文本输入控件（`TextArea`/`TextField`）；
3. `estimated_draws >= 4`（合并收益高于离屏层分配成本）；
4. 子树为独立逻辑边界（如 `Region` 根、稳定 `Card`/`HStack`/`VStack` 或无动态槽位的 `StaticChunk`）。

仅当节点实际声明了 `motion` 或动态 `opacity`/`scale`/`translate` 时，`needs_presentation_scope` 才为 `true`；其余静态节点在 `DisplayListBuilder` 中直接扁平化为无 Scope 包装的连续 `DrawCommand`。

## 4. `SlotBinder` 晚绑定与 `.pir` 二进制格式

- **`SlotId` / `ActionId` 仅在单份 IR 内有效**：C++ 原生业务模块（由 `prismc emit-cpp` 可选生成）保存的是名称+类型符号表，挂载或 UI 热重载时由 Host `SlotBinder` 在 `< 1 µs` 内完成重绑定，热路径仍为 O(1) 整型数组访问。
- **`.pir` 编码安全约束**：采用小端定长头部 + 逐段长度前缀编码，解码器严格校验魔数、版本、段越界、字符串 UTF-8/范围与索引合法性，并校验整体 SHA-256 摘要，任何损坏或畸形输入均确定性报错。
