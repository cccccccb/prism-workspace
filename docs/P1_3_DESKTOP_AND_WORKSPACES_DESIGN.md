# P1-3 阶段三：Prism Desktop 与 Workspaces 工作组缩放总览设计规范

> **状态**：设计定稿（已与用户对齐 2 张风格 A 极光玻璃概念效果图及 4 项核心架构决策）
> **前置基线**：P1-3 阶段一（`prism.shell` + `prism-topbar`）、P1-3 阶段二（`prism-dock` 三层胶囊 + 模块化 `prism-shell-plugins`）
> **遵循规范**：[CODING_STYLE.md](CODING_STYLE.md)、[RELEASE_POLICY.md](RELEASE_POLICY.md)（Pre-release 单一契约，不递增内部版本号）、[SURFACE_MATERIALS.md](SURFACE_MATERIALS.md)、[MOTION_PRESENTATION_SPEC.md](MOTION_PRESENTATION_SPEC.md)

---

## 1. 设计目标与核心体验原则

1. **极简、留白、零文字疲劳**：
   - 桌面画布（`prism-desktop`）默认呈现大片纯净壁纸，**不做**与 i3/BSP 平铺模式冲突的传统桌面快捷方式图标网格；应用启动由 Dock 中心胶囊、应用中心与 AI Lens 承担。
   - 右键菜单、壁纸快选浮层、工作组微缩条全部坚持 **图标优先 + 极短词**，杜绝说明段落和引导标语。
2. **原生适配 i3 / BSP 的工作组空间缩放（非 Windows 打散重排）**：
   - Prism 的每个工作组天然是无重叠的几何平铺布局。进入 Workspaces 总览时，**直接将当前工作组的整套实时 BSP 窗口通过合成器平滑缩放到中央极光玻璃舞台框中**，保留真实分屏拓扑与清晰 1:1 排版（不触发客户端重排变形）。
   - 左右边缘露出相邻工作组预览卡，Dock 上方浮出毛玻璃 **Workspace Switcher Strip**（按真实 BSP 几何绘制极简微缩拓扑块 + `+` 新建按钮）；切到空工作组或新建后，Dock 保持常驻可点，直接启动应用即刻自动平铺并退出总览。
3. **零外挂进程、严格分层边界**：
   - 复用现有 `prism-wm`（Layer 1 合成 + `SurfaceGeometry` 硬件缩放）、`prism-desktop`（Layer 0 / Z-0 全屏画布 + 总览舞台背景与微缩条）和 `prism-dock`（Layer 2 三层胶囊），不新增额外常驻进程、不走裸 shell / 未鉴权 IPC 旁路。

---

## 2. 分层架构与 Z-Order 协同

利用 `prism-wm` 现有的 4 层 `wlr_scene` 图结构（[wlr_server_frames.cpp](../prism/src/wm/wlr_server_frames.cpp) `InitSceneGraph`），无需新增 Wayland 窗口或表面，各层天然咬合：

```text
Layer 3 (hud_tree_)        : 调试性能 HUD（仅调试开关开启）
Layer 2 (chrome_tree_)     : prism-topbar（顶部悬浮栏） + prism-dock（底部三层胶囊，总览态保持可见可交互）
Layer 1 (windows_tree_)    : 活跃工作组的真实 BSP 应用窗口
                             - 常态：100% 占满可用工作区
                             - 总览态：由 SurfaceGeometry 硬件缩放至 overview_stage_bounds（~66% 居中）
Layer 0 (background_tree_) : prism-desktop（全屏 Z-0）
                             - 常态：动态壁纸 + 可选左上角无框时钟 + 右键毛玻璃菜单 + 内联壁纸快选浮层
                             - 总览态：壁纸轻压暗幕布 + 居中极光舞台外框（含 "Workspace N" 顶标）
                                      + 左右相邻工作组露边预览卡 + 底部毛玻璃工作组微缩拓扑条
```

### 输入事件天然路由优势
- **总览态点击舞台框内有窗口区域**：指针命中 Layer 1 `windows_tree_` 中的缩放窗口 → `prism-wm` 通过 `SurfaceGeometry::Hit()` 精准定位被点击窗口 → 聚焦该窗口并平滑退出总览态。
- **总览态点击舞台框外（底部工作组微缩条、左右露边预览卡、空白幕布、空工作组舞台）**：Layer 1 无窗口遮挡，事件直接落到 Layer 0 `prism-desktop`，驱动切组、新建、删除空组或退出总览，零额外输入劫持黑魔法。
- **总览态点击 Topbar / Dock**：Layer 2 优先级最高，可直接点 Dock 启应用（新窗口映射入当前工作组后自动退出总览）或再点 `Workspaces` 图标退出总览。

---

## 3. `prism-desktop` 桌面画布层设计

### 3.1 动态壁纸引擎（不再硬编码单张图片）
- **配置项（`prism.settings`，全会话持久化与实时订阅）**：
  - `system.desktop.wallpaper`（string）：内置壁纸 ID（如 `"anime_girl"`、`"ocean_sunset"`）或绝对文件路径（用户通过文件选择器选取）。默认 `"anime_girl"`。
  - `system.desktop.wallpaper_fit`（string）：`"cover"`（默认）| `"contain"` | `"fill"`。
  - `system.desktop.show_clock`（bool）：默认 `true`（左上角极简无框环境时钟开关）。
- **内置壁纸目录**：直接扫描已安装的 `/usr/share/prism/wallpapers/`（开发态回退 `resources/wallpapers/`），涵盖现有 7 张高质感壁纸（`anime_girl.png`、`ocean_sunset.jpg`、`anime_balcony.png`、`chill_anime.png`、`sunset_anime.png`、`cyber_night.jpg`、`deep_space.jpg`），按清单自动枚举不写死数量。
- **壁纸加载路径**：通过 `prism-desktop` 模块解析有效绝对路径并驱动 `Image(path, fit: ...)`（验证 `prism_runtime` 对本地文件路径图像加载的支持；若需要通过 `assets` / `file://` 加载则在 3.2 阶段统一核验并对齐）。

### 3.2 可选极简环境时钟（默认开启，可右键一键关闭）
- **定位**：屏幕左上角安全区内（Topbar 下方留白约 `42px`、左侧留白 `44px`），仅在**常态（非总览态）**且 `show_clock == true` 时显示；有全屏/平铺窗口覆盖时自动处于 Z-0 层之后不干扰应用。
- **样式**：无外框、无底板，纯光学玻璃印刷质感：
  - 主时间：`HH:MM`（`52px` 轻字重，柔和投影确保浅色/深色壁纸下均清晰可读）
  - 副行：`Tue, Dec 23  ·  Workspace 1`（`13px` 半透明白，工作组名实时跟随 `LayoutSnapshot` 活跃工作组更新）
- **插件扩展预留**：保留 `prism.shell` `Slot::Desktop` 枚举位，二期可接入天气 / 媒体 / AI 状态等桌面轻组件。

### 3.3 桌面右键毛玻璃菜单（Context Menu）
- **触发**：在桌面空白画布右键点击（常态下），在鼠标附近弹出 `200px` 宽、真实 GPU 背景模糊（`material: "panel"`）的紧凑毛玻璃菜单。
- **菜单项（纯图标 + 短词，零副标题）**：
  1. `[image]` `Wallpaper` → 打开内联毛玻璃壁纸快选浮层
  2. `[plus]` `New Workspace` → 发送 `CreateWorkspace` 并进入总览态 / 切至新工作组
  3. `[grid]` `Widgets`（右侧附轻量开关圆点 / 切换状态）→ 切换 `system.desktop.show_clock`
  4. 极细分隔线（`@hairlineDivider`）
  5. `[monitor]` `Display` → 启动/聚焦 `demo_settings`
  6. `[settings]` `Settings` → 启动/聚焦 `demo_settings`

### 3.4 内联毛玻璃壁纸快选浮层（Wallpaper Quick-Picker）
- **定位**：轻量毛玻璃卡片（宽 `360px`，真实背景模糊，`lightDismiss`），不跳转重型设置页即可秒换壁纸。
- **内容**：
  - 3 列缩略图网格展示内置壁纸（`16:10` 圆角卡片，当前激活项带极光蓝高亮描边）
  - 底部一行紧凑操作：左侧 `Fit` 轻量切换（可选）+ 右侧 `Browse...` 按钮（调用 `prism.file_chooser` 选择本地 PNG/JPG 壁纸并写入 `system.desktop.wallpaper`）。

---

## 4. Workspaces 工作组缩放总览设计

### 4.1 视觉比例与舞台几何（以 `1280×720` 为基准，随输出等比自适应）
设主输出逻辑尺寸为 `(W, H)`，可用工作区（扣除 Topbar 与 Dock 安全区）为 `usable = (ux, uy, uw, uh)`：
- **居中缩放舞台矩形 `overview_stage_bounds`**：
  - 缩放系数 `s = 0.66`（在 `1280×720` 上舞台约为 `845×416`，居中悬浮于 Topbar 下方与 Workspace Strip 上方之间，四周留足呼吸空间）。
  - 舞台框圆角 `18px`，外圈绘制极细极光渐变描边（青蓝 → 紫蓝），顶部居中悬浮迷你胶囊标牌 `Workspace N`（高 `22px`、圆角 `11px`）。
- **左右相邻工作组露边预览卡**：
  - 若当前工作组索引 `i > 0`，左边缘露出工作组 `i - 1` 的玻璃预览卡（缩放到 `~58%` 高度，半透明微暗，内部绘制该工作组的真实 BSP 几何块轮廓）；点击即切换至左侧工作组。
  - 若存在右侧工作组 `i + 1`，右边缘露出工作组 `i + 1` 的玻璃预览卡；若已在最后一个工作组，右侧露出微弱半透明 `+` 虚影卡提示可向右新建。
- **底部毛玻璃工作组微缩拓扑条（Workspace Strip）**：
  - 悬浮于 Dock 正上方 `14px` 处，居中自适应宽度，圆角 `14px`，真实背景模糊（`material: "panel"`）。
  - 每个工作组卡片尺寸 `80×48`（圆角 `9px`）：
    - **非空工作组**：根据 `LayoutSnapshot.nodes` 中属于该工作组的 `LayoutNodeKind::View` 节点 `tile_bounds`，按 `usable` 归一化后在卡片内绘制极简半透明玻璃微缩矩形块（最多支持 8 个分屏块），右下角悬浮 `16×16` 圆形序号角标（活跃工作组为极光高亮描边 + 亮色序号）。
    - **空工作组**：深色半透明底板 + 居中 `6px` 柔和圆点 + 序号角标；当总工作组数 > 1 时，空工作组右上角提供轻盈 `×` 关闭按钮。
  - 最右侧紧跟 `36×48` 圆角玻璃 `+` 按钮（点击创建新工作组并立即切入）。

### 4.2 `prism-wm` 合成器工作组缩放管线（核心工程）

#### A. 工作组管理扩展（`TreeEngine` / `Compositor`）
- 现有能力：`SwitchWorkspace(name)`（按需创建并切换）、`MoveWindowToWorkspace(win, name)`、`GetWorkspaces()`。
- 新增能力：
  - `CreateNewWorkspace()`：分配最小未占用的正整数编号（如已有 `1, 2` 则创建 `3`），切换为活跃工作组。
  - `RemoveWorkspace(name)`：仅允许移除**空工作组**且**不能删除唯一工作组**；若被移除组恰好是活跃组，自动切换至左侧相邻工作组。
  - `SwitchWorkspaceRelative(int delta)`：按工作组列表顺序向左/向右切换；向右越界时（可选参数 `create_if_end`）可创建新工作组。

#### B. 真实 GPU 缩放动画（复用 `SurfaceGeometry`）
- 在 `WlrServer` 中新增 `OverviewController`（独立拆分模块 `wlr_server_overview.{hpp,cpp}`，严格遵守 ≤ 800 行规则）：
  - 状态：`bool overview_active_{false}`，`LogicalRect overview_stage_bounds_{}`，`std::vector<std::unique_ptr<SurfaceGeometry>> overview_geometries_`。
  - **进入总览（`SetOverview(true)`）**：
    1. 关闭打开的 XDG popups，退出全屏/沉浸态冲突（保留原布局树拓扑不变）。
    2. 按当前主输出尺寸计算 `overview_stage_bounds_`。
    3. 对当前活跃工作区内每个可见 `WlrXdgView`，将其正常 BSP 矩形 `src = view->target_bounds` 按统一仿射映射投影到舞台内目标矩形 `dst`：
       $$dst.x = stage.x + (src.x - usable.x) \cdot s, \quad dst.y = stage.y + (src.y - usable.y) \cdot s$$
       $$dst.w = src.w \cdot s, \quad dst.h = src.h \cdot s$$
    4. 为每个视图创建 `SurfaceGeometry`，调用 `Start(src, dst, style, overview_style, spec)`，复用 `prism` 阻尼弹簧曲线（`group.geometry` / `overview.zoom`）驱动 `wlr_scene_buffer_set_dest_size` 硬件缩放，**客户端不收到 `configure` 缩小事件，零排版变形**。
    5. 立刻广播更新后的 `LayoutSnapshot`（`overview_active = true`, `overview_stage_bounds`），触发 `prism-desktop` 与 `prism-dock` 同步进入总览视觉态。
  - **总览态下切换工作组**：
    - 释放旧工作组的 `overview_geometries_` 并恢复其原始 `wlr_scene` 尺寸 → 切换活跃工作组 → 立刻为新工作组可见视图建立缩放后的 `overview_geometries_` → 广播 `LayoutSnapshot`。
  - **退出总览（`SetOverview(false)`）**：
    - 为所有 `overview_geometries_` 启动反向弹簧 `Start(current_scaled, native_bsp_bounds, ...)`，动画 settle 后调用 `Restore()` 彻底归还原生 1:1 场景节点；立即同步广播 `overview_active = false`。
  - **自动退出触发条件**：总览态下有新普通应用窗口（`shell_role == 0 && !dialog`）在活跃工作区 `HandleXdgMap` 映射成功时，自动退出总览并平铺展示新应用。
  - **软件渲染降级**：`wlr_scene_buffer_set_dest_size` 由 wlroots 在 Pixman/GLES2 渲染后端统一支持（GLES2 硬件双线性缩放，Pixman 软件缩放），无需独立分支即可双后端兼容。

#### C. 总览态输入与全套快捷键（`wlr_server_input.cpp`）
- **全局快捷键**：
  - `Super + Tab`：切换工作组缩放总览（`ToggleOverview`）
  - `Super + Ctrl + Left` / `Super + Ctrl + Right`：向左 / 向右切换工作组（末尾向右不越界或在总览态支持创建）
  - `Super + 1..9` / `Super + Shift + 1..9`：保持已有行为（总览态下切组保持在总览内并刷新缩放视图）
- **总览态独占键盘导航（`overview_active_ == true` 时优先拦截）**：
  - `Left` / `Right`：左右切换工作组
  - `N` / `=` / `+`：新建工作组并切入
  - `Enter` / `Escape` / `Super + Tab`：退出总览
- **总览态指针点击**：
  - 点击命中 Layer 1 缩放窗口（`HitSurfaceGeometry`）→ 聚焦对应窗口（`FocusWindow`）+ 平滑退出总览（不把这次“选窗点击”误透传给应用内部按钮）。

---

## 5. 协议与契约扩展（Pre-Release 单一契约）

严格遵循 [RELEASE_POLICY.md](RELEASE_POLICY.md)：不递增内部版本号，同步迁移所有生产端、消费端与构建目标。

### 5.1 `LayoutSnapshot` / `PrismLayoutStateV1` 增量字段
在 [layout_snapshot.hpp](../prism/include/prism/contracts/layout_snapshot.hpp) 与 [app_control.h](../prism/include/prism/contracts/app_control.h) 末尾追加：
- `bool overview_active{false}`（C ABI：`uint32_t overview_active`）
- `LogicalRect overview_stage_bounds{}`（C ABI：`PrismLogicalRectV1 overview_stage_bounds`）

同步更新编解码与桥接：
- `layout_snapshot.cpp`（Encode/Decode/Validate）
- `prism-launcher`（`LayoutSnapshotCache` 转发）
- `prism-app-host`（填充 `PrismLayoutStateV1`）

### 5.2 受信 Shell 工作组控制命令（`WorkspaceCommand`）
在 [control_protocol.hpp](../prism/include/prism/launch/control_protocol.hpp)、[app_control.h](../prism/include/prism/contracts/app_control.h) 与 `PrismHostApiV1` 新增受 `ShellPermit` 鉴权的强类型工作组命令（仅 `ShellRole::Desktop` / `ShellRole::Dock` / `ShellRole::TopBar` 允许调用，普通应用一律拒绝）：

```cpp
enum class WorkspaceCommandOp : std::uint8_t {
    ToggleOverview = 1,
    EnterOverview = 2,
    ExitOverview = 3,
    SwitchWorkspace = 4,     // target_name
    SwitchRelative = 5,      // delta (-1 / +1)
    CreateWorkspace = 6,
    RemoveWorkspace = 7,     // target_name
    FocusNode = 8,           // node_id (exits overview and focuses node)
};
```

### 5.3 `prism-wm` IPC 命令扩展（供 `prism-mcp` 与自动化验收使用）
在 [wlr_server_ipc.cpp](../prism/src/wm/wlr_server_ipc.cpp) 新增：
- `overview [on|off|toggle]` → 返回 `{ status, overview_active, active_workspace }`
- `workspace_create` → 创建新工作组并切换，返回 `{ status, workspace, active_workspace }`
- `workspace_remove <name>` → 移除空工作组，返回 `{ status, workspace, active_workspace }`

---

## 6. 分阶段编码与验收路线

| 阶段 | 核心交付范围 | 验收标准 |
| :--- | :--- | :--- |
| **Phase 3.1** | **`prism-wm` + 控制契约底座**：`TreeEngine` 新建/删除/相对切换工作组、`wlr_server_overview.{hpp,cpp}`（`SurfaceGeometry` GPU 缩放 + 弹簧动效 + 点击选窗 + 全套快捷键）、`LayoutSnapshot` 新增 `overview_active`/`overview_stage_bounds`、`WorkspaceCommand` 全链路打通、IPC 命令扩展 | x86_64 编译零警告；通过 `prism-wm` IPC 验证 `overview on/off`、`workspace_create/remove`、`Super+Tab`、点击缩放窗口聚焦退出，且 `check-code-style.py` 通过 |
| **Phase 3.2** | **`prism-desktop` 桌面画布层**：动态壁纸引擎（扫描 7 张内置壁纸 + `prism.settings` 实时同步 + `file_chooser` 自定义壁纸）、左上角极简无框环境时钟（跟随活跃工作组）、右键毛玻璃菜单、内联毛玻璃壁纸快选浮层 | 真机 GLES2 实拍验证：干净桌面 + 环境时钟、右键菜单、壁纸快选切换实时生效、时钟显隐切换生效 |
| **Phase 3.3** | **Workspaces 工作组缩放总览 UI & Dock 联动**：`prism-desktop` 总览态幕布 + 极光舞台框 + 左右露边预览卡 + 底部真实 BSP 几何微缩条（含 `+` / 空组关闭）、`prism-dock` `Workspaces` 按钮直连 `ToggleOverview` 并点亮高亮态、移除 Dock 原占位气泡 | 真机 GLES2 多窗口（Notepad + Music + Settings 真实平铺）实拍验证：总览缩放态、左右切换、新建空工作组、从 Dock 启应用自动平铺退出总览 |
| **Phase 3.4** | **全链路真机复核 + ARM64 交叉编译验收**：复核设计一致性、性能与规范（单文件 ≤ 800 行、零额外拷贝、无 `tests/` 越权改动）、ARM64 全目标编过 | 全部真机实拍通过用户验收，最终提交 P1-3 阶段三 commit |

---

## 7. 已知边界与二期演进项（本次不越界）
- **总览态拖拽窗口跨工作组投放**（一期使用快捷键 `Super+Shift+1..9` 移窗，二期补齐拖拽投放）。
- **左右露边相邻工作组渲染多组实时 GPU 离屏快照**（一期露边卡绘制该工作组真实 BSP 几何玻璃预览，聚焦与性能更稳健，二期按需开启多组离屏快照）。
- **第三方桌面组件插件（`Slot::Desktop`）**（一期完成内置环境时钟与布局插槽预留，二期开放完整第三方插件协议）。
