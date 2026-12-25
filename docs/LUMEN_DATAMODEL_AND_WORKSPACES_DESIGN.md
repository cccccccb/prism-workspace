# Lumen `DataModel` 与 Workspace-First 预设/Dock 联动架构设计

## 1. 设计目标与 OS 分层边界

本设计分两大阶段解决两项耦合的 OS 级架构需求：
1. **阶段 A（语言与运行时底座）—— Lumen 一等公民 `DataModel`**：
   - 将不同数据域从扁平 `app { state {} }` 中解耦为独立声明的 `pub model`；
   - 原生支持 `pub struct` 嵌套 `list<Struct>`，彻底消除 `has_t0..t3` / `has_opt0..opt2` 拍扁样板；
   - 在编译期 IR 与运行时内置声明式 `query`（过滤/排序）与 `pager`（自动分页 + `.pages` 页点投影），消除 C++ 侧手工搜索/切片/页码胶水；
   - 在 C ABI（`app_module.h`）与 `prismc --emit-cpp` 增加增量模型变更接口（`Upsert` / `Remove` / `Move` / `Clear` / `ReplaceAll`）及嵌套列表传递（`PRISM_VALUE_LIST_V1`）。
2. **阶段 B（OS 空间与桌面联动）—— Workspace-First 预设工作组与自适应四胶囊 Dock**：
   - **单一空间心智**：切预设 = 切换已打开工作组，或创建/复用空工作组并应用预设（不再在同一工作组内引入第二套虚拟子工作组概念）；
   - **独立 `prism.presets` 系统服务**（`prismd`）：持久化用户自定义预设与系统只读默认预设（`resources/svc/presets.d/`），并向 `prism-mcp` 暴露；
   - **`prism-wm` 槽位占位（`SlotPlaceholder`）+ `prism-launcher` 目标槽位透传**：一键打开多应用预设时并发启动，所有窗口凭受信任 `Grant(workspace, slot_id)` 精准落入各自 BSP 叶子槽位；
   - **Dock 自适应 4 胶囊架构（不同数据不同管理，零空占位）**：
     - 左胶囊：空间入口（`Apps` · `Workspaces` · `AI`），**不在 Dock 放置保存预设按钮**；
     - 中左胶囊（**工作组胶囊**，绑定 `WorkspacePresetsModel.dock_strip`）：横向展示用户 Pin 的工作组与 AI 推荐工作组（AI 项带专属极光/星芒标识）；无 AI 推荐不硬留空位，无任何项时整颗胶囊通过 `group.geometry` FLIP 自动折叠隐藏；
     - 中右胶囊（**当前工作组运行应用胶囊**，绑定 `ActiveWorkspaceAppsModel`）：仅展示当前活跃工作组运行中的应用，空工作组时自动折叠隐藏；
     - 右胶囊：控制微矩阵 + 电源。
   - **Workspace Overview 按需保存 + 搜索与多页展示**：
     - 仅当工作组含运行应用且尚未存为预设时，卡片右上角浮现 `+ Save`；
     - 顶部搜索与分类（`All` / `Pinned` / `AI`）+ 底部多页预设蓝图带（直接由 `WorkspacePresetsModel.overview_page` + `.pages` 驱动）。

---

## 2. 阶段 A：Lumen `DataModel` v1 完整规范

### 2.1 语言语法（`Lumen`）

```prism
pub struct SlotRect {
    x: number
    y: number
    w: number
    h: number
    icon: string
}

pub struct WorkspacePreset {
    id: string
    name: string
    category: string
    pinned: bool
    ai_recommended: bool
    open_workspace_id: number
    slots: list<SlotRect>
}

pub model WorkspacePresetsModel {
    items: list<WorkspacePreset> key id

    query dock_strip = items
        where item.pinned || item.ai_recommended
        order by item.ai_recommended asc

    query filtered = items
        where (state.filter == "all"
            || (state.filter == "pinned" && item.pinned)
            || (state.filter == "ai" && item.ai_recommended))
          && (state.query == "" || contains_ci(item.name, state.query))

    pager overview_page = filtered
        page state.page
        size 5
}

app PrismDesktop {
    models {
        presets: WorkspacePresetsModel
        active_apps: ActiveWorkspaceAppsModel
    }

    state {
        query: string = ""
        filter: string = "all"
        page: number = 0
    }

    layout {
        if (models.presets.dock_strip.count > 0) {
            for card in models.presets.dock_strip key card.id {
                for slot in card.slots index i count n key i {
                    ...
                }
            }
        }

        for dot in models.presets.overview_page.pages key dot.index {
            ...
        }
    }
}
```

### 2.2 表达式与内建查询属性

1. **新增内建函数（`ir::BuiltinFn`）**：
   - `contains(text: string, needle: string) -> bool`
   - `contains_ci(text: string, needle: string) -> bool`（ASCII 大小写无关子串匹配）
2. **模型/查询/分页器只读派生属性（`ExprOpCode::LoadModelMetric`）**：
   - `models.<m>.count` (`number`)、`models.<m>.empty` (`bool`)
   - `models.<m>.<query>.count` (`number`)、`models.<m>.<query>.empty` (`bool`)
   - `models.<m>.<pager>.count` (`number`，当前页条目数)
   - `models.<m>.<pager>.total_count` (`number`，过滤后总条目数)
   - `models.<m>.<pager>.page` (`number`，自动裁剪后的当前页索引 `0..page_count-1`)
   - `models.<m>.<pager>.page_count` (`number`，总页数，最小为 `1`)
   - `models.<m>.<pager>.has_prev` / `has_next` / `empty` (`bool`)
3. **内置分页点投影（`<pager>.pages`）**：
   - 每个 `pager` 自动提供虚拟列表 `.pages`，元素字段为 `{ index: number, active: bool }`，可直接驱动分页圆点而无需任何 C++ 胶水数组。
4. **嵌套循环作用域**：
   - `for child in parent.slots key ...` 支持读取内层 `child.*` 与外层 `parent.*` 字段（`ExprOpCode::LoadItemField` 携带 `arg_a = field_index, arg_b = scope_depth`，`0` 表示当前最内层循环）。

### 2.3 PIR 二进制契约（Pre-release 单契约，保持 `kPirFormatVersion = 1`）

- `StructFieldDesc` 复用既有 `nested_struct` 索引表示 `ValueType::List` 字段的元素结构体布局；
- `CompiledPackageIR` 新增表：
  - `std::vector<ModelDesc> models`（`name`, `backing_slot_id`, `item_struct_layout`, `key_field_index`, `queries`, `pagers`）
  - `std::vector<ModelQueryDesc> model_queries`（`name`, `model_index`, `source_query`, `where_expr`, `order_by_expr`, `order_desc`, `dep_slots`）
  - `std::vector<ModelPagerDesc> model_pagers`（`name`, `model_index`, `source_query`, `page_expr`, `page_size_expr`, `dep_slots`）
  - `std::vector<std::uint32_t> model_dep_slots`
- `KeyedListDesc` 新增 `ListSourceKind`（`SlotList` / `ModelItems` / `ModelQuery` / `ModelPagerItems` / `ModelPagerPages` / `NestedField`）与 `source_index` / `nested_field_depth`。
- 依赖边自动登记：任何 `query` / `pager` 引用的 `state.*` / `local.*` 槽位以及模型自身的 `backing_slot_id` 全部写入 `slot_deps`，确保改一个搜索词或 `Upsert` 单条记录时自动增量触发精确 `BatchDelta` 与 FLIP。

### 2.4 C ABI 与 `prismc --emit-cpp` 增量接口

- `PrismValueKindV1` 新增 `PRISM_VALUE_LIST_V1 = 5`，`PrismValueV1::as.list` 指向 `const PrismListSliceV1 *`，支持递归传递嵌套 `list<Struct>`；
- `PrismHostApiV1` 尾部新增可选 `patch_slot_list(void *context, uint32_t local_slot, const PrismListDeltaV1 *delta)`，支持 `ReplaceAll` / `Upsert` / `Remove` / `Move` / `Clear`；
- `StateStore` 支持 `ApplyListDelta` 与按需懒缓存的 `ModelProjectionCache`（在 `CommitBatch()` 时仅重算脏查询/分页器，单帧内最多计算一次）；
- `cpp_emitter.cpp` 为每个 `models { <alias>: <ModelName> }` 生成强类型 `ModelHandle`（如 `writer.Presets().Upsert(...)` / `Remove(key)` / `Move(key, idx)` / `Clear()` / `ReplaceAll(span)`）。

---

## 3. 阶段 B：Workspace Presets + WM 槽位占位 + 四胶囊 Dock 路线图

1. **阶段 B1**：`prism/protocols/idl/presets.pidl` + `prismd` `PresetsService` + `resources/svc/presets.d/` + MCP 工具自动发现。
2. **阶段 B2**：`prism-wm` 声明式 BSP 拓扑应用 + `SlotPlaceholder` 占位 + `LayoutSnapshot` 暴露工作组 `preset_id` + `prism-launcher` 并发启动 `Grant(target_workspace, target_slot_id)` 精准落位。
3. **阶段 B3**：使用阶段 A 的 Lumen `DataModel` 重构 `prism-dock`（自适应四胶囊：工作组胶囊 + 当前应用胶囊均按数据动态显隐）与 `prism-desktop` Overview（未保存工作组按需 `+ Save`、搜索过滤、多页蓝图带与 AI 推荐位）。
4. **阶段 B4**：Intel x86_64 实机压测与动效手感验收。
