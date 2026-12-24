# P1-4 交互动效体系与 Lumen 声明式进出场设计

> 状态：设计定稿（分 3 阶段实施）。遵循 [RELEASE_POLICY.md](RELEASE_POLICY.md) 单一开发契约原则（不新增历史兼容层、不升级版本号），严格遵守 [CODING_STYLE.md](CODING_STYLE.md) 及 60 FPS（Pi 4B / Intel ADL-N GLES2）性能红线。

## 1. 设计目标与分层边界

围绕桌面与全系统的高频微交互，确立“**合成器管跨表面大动效、Lumen 管窗口内零重排微动效、动效包统一数据驱动**”的三层分工：

| 层次 | 负责场景 | 渲染路径与性能红线 |
| :--- | :--- | :--- |
| **层 A：WM GPU 纹理投影（`prism-wm`）** | 右键菜单、所有 `xdg_popup` 壳层弹框（App Center / AI Lens / Control Center / Topbar 面板）、模态 Dialog、工作区切换/跳转滑动 | 客户端仅静态渲染 1 帧、`SurfaceEffects` 模糊仅采集 1 次；WM 以 `SurfaceProjection::PresentAffine` 零额外离屏着色器驱动 60 FPS 硬件缩放/位移/淡入淡出，退场通过 `Freeze()` 零闪白，终态自动恢复 `direct_scanout`。 |
| **层 B：Lumen 声明式 `enter` / `exit`（`prismc` + Runtime）** | 空工作区 Overview 进出场、桌面/顶栏时钟数字滚轮跳动、工作区微缩条增删、任意应用的空态/列表/标签切换 | 编译期硬性限定 `enter` / `exit` 仅允许 `Visual` 呈现属性（`opacity`、`translateX/Y`、`scale/scaleX/scaleY`），**绝对禁止触发布局重排**；退场节点转入不可交互 `ExitGhost` 槽位，局部脏区重绘，播完自动回收。 |
| **层 C：`motion.prism` 数据驱动词表** | 统一定义 `popup.open/close`、`workspace.switch`、`digit.tick` 及 `popup.menu` / `popup.panel` / `workspace.slide` 编排 | `prism` / `subtle` / `instant` 三套动效包通过 `extends` 继承自动生效，`reducedMotion: true` 全局自动降为 0ms 瞬切。 |

---

## 2. 阶段 1：`motion.prism` 词表 + WM `WlrXdgPopup` GPU 进出场动画

### 2.1 `motion.prism` 新增语义词表

在 [resources/motions/prism/motion.prism](../resources/motions/prism/motion.prism) 新增：

- **Timing / Spring**：
  - `D.Spring("popupEnter", responseMs: 185, dampingRatio: 0.90)`
  - `D.Timing("popupExit", durationMs: 110, easing: "cubic-bezier(0.4, 0.0, 1.0, 1.0)")`
  - `D.Spring("workspaceSwitch", responseMs: 280, dampingRatio: 0.92)`
  - `D.Spring("digitRoll", responseMs: 220, dampingRatio: 0.88)`
- **Named Transitions**：
  - `popup.open` → `popupEnter`
  - `popup.close` → `popupExit`
  - `workspace.switch` → `workspaceSwitch`
  - `digit.tick` → `digitRoll`
- **Choreographies**：
  - `popup.menu`（右键菜单 / 子菜单）：`EnterPose(translateX: 0, translateY: -6, scale: 0.94, originX: 0, originY: 0, opacity: 0)`
  - `popup.panel`（壳层弹框）：`EnterPose(translateX: 0, translateY: 10, scale: 0.95, originX: 0.5, originY: 1, opacity: 0)`
  - `workspace.slide`（工作区转场）：`EnterPose(translateX: 160, translateY: 0, scale: 0.97, originX: 0.5, originY: 0.5, opacity: 0)`

`subtle` 与 `instant` 动效包同步覆写对应轻量化/零时长参数。

### 2.2 `SurfaceProjection` 扩展支持 `WlrXdgPopup`

复用 `prism/src/wm/wlr_surface_projection.*` 现有 GPU 投影与 `PresentAffine` 快速通道：

1. **新增 `SurfaceProjection::StartPopup(WlrXdgPopup *, SurfaceEffects *, SurfaceProjectionPose from, SurfaceProjectionPose target, const contracts::MotionTransition &)`**：
   - 将 `proxy` 节点挂在 `popup->owner->scene_tree` 顶层（保证嵌套子菜单关闭时父菜单销毁不会误杀退场动画，且与同 owner 层级一致）。
   - `Capture(effects)` 统一采集 `effects->PresentationNodes(popup_surface)` + `&popup->tree->node`，把磨砂背景与弹窗内容一次性合成至单张离屏纹理，后续动画帧 100% 命中 `GroupIfChanged` 缓存并通过 `PresentAffine` 直接硬件合成。
   - `window_bounds` 取 `popup->tree` 的全局坐标与 `wlr_xdg_surface_get_geometry` 的功能尺寸（不含阴影溢出），使缩放轴心精准落在功能卡片边缘或鼠标角。
2. **方向感知锚点姿态推导**：
   - 根据 `popup->native->scheduled.rules`（`anchor_rect` 与实际 `geometry` 相对位置）及 `owner->shell_role` 自动选择轴心与位移方向：
     - **Dock 上弹**（`popup_bottom <= anchor_center_y`）：`origin(0.5, 1.0)`，`translateY: +|y|`（自 Dock 向上轻弹）；
     - **Topbar 下弹**（`popup_top >= anchor_center_y`）：`origin(0.5, 0.0)`，`translateY: -|y|`（自顶栏向下轻落）；
     - **桌面右键菜单 / 光标菜单**（`Desktop` 或锚点为 1px 点位）：使用 `popup.menu`，按弹窗相对锚点所在象限选 `originX ∈ {0, 1}`、`originY ∈ {0, 1}`，从鼠标尖端自然展开；
     - **侧向子菜单**：按左右方向设 `originX ∈ {0, 1}`、`translateX: ∓6`。
3. **生命周期与零闪白退场**：
   - **入场**：`WlrXdgPopup::Map` 调度帧 → `PrepareDialogPresentations()` 在 `UpdateSurfaceEffects()` 构建好磨砂背景后立刻 `Prepare()`，首帧即带完整磨砂并从隐藏姿态平滑弹入；入场完成后立即归还原生 `popup->tree`（零代理开销）。
   - **退场**：在 `DismissXdgPopup` 与 `WlrXdgPopup::Unmap` 禁用 `popup->tree` **之前**触发 `BeginPopupExitPresentation(popup)`：若仍在入场中则直接 `Freeze()` + `Retarget(hidden, popup.close)`；若已归还原生则同步抓拍当前原生树与磨砂背景 1 帧后 `Freeze()` 并播放 110ms 快速轻缩淡出。
   - **并发与中断**：同一 `owner` 打开新弹框时立即清理其旧退场残留；输出变更 / 主题变更 / 降低动效模式均自动安全清零并恢复 `direct_scanout`。

---

## 3. 阶段 2：Lumen 声明式 `enter` / `exit` 过渡与微交互落地

### 3.1 语言与 IR 契约扩展

- 在 `preset` 与 `Visual` 声明内支持可选的 `enter { ... }` 和 `exit { ... }` 块：
  - 编译期严格白名单：仅允许 `opacity`、`translateX`、`translateY`、`scale`（展开为 `scaleX/scaleY`）、`scaleX`、`scaleY`；若写入布局属性直接编译报错。
  - `pir_codec` / `PresetDesc` / `NodeDesc` 追加紧凑定长 `LifecyclePoseDesc`（`has_enter` / `has_exit` 与呈现初末值，沿用 `format_version = 1`）。
- **Runtime 生命周期与 `ExitGhost`**：
  - **Mount**：新节点具备 `enter` 姿态时，首帧以 `enter` 值启动呈现轨道向常态目标过渡。
  - **Unmount**：`if` 条件翻假或 Keyed `for` 中旧 key 被移除/替换时，Scene 将该节点快照转入非交互式 `ExitGhost` 列表（不参与命中测试与无障碍树，不阻塞布局），原地播放至 `exit` 姿态后释放；若同一 key/分支在退场途中重新挂载，直接中断重瞄，零闪烁。

### 3.2 首批微交互接入
1. **空工作区 Overview 进出场**（`prism-desktop`）：Overview 遮罩、空工作区居中舞台卡片、底部工作区微缩条与左右 Peek 卡片接入 `enter` / `exit`，空工作区按 `Super+Tab` 与有窗口态同样丝滑。
2. **时钟数字跳动动画**（`prism-desktop` 环境时钟）：按位拆分为稳定槽位与变动数字 key（`clock_h0/h1/m0/m1` + `Visual(preset: ClockDigitRoll, key: glyph)`），放入 `Card(clip: true)`，分钟变化时通过 `RemountKeyPatch` 原地增量重挂，仅变动数字位播放 `ClockDigitRoll`（旧数字上滑淡出、新数字自下弹入），零全树重建。（`prism-topbar` 顶栏与任意插件文字滚动动效见第 5 节原生 `Text.textMotion` 引擎设计。）
3. **工作区条卡片增删动画**（`prism-desktop`）：新增/删除工作区时，底部微缩条卡片平滑弹性展开与轻缩退场。

---

## 4. 阶段 3：WM `WorkspaceTransition` 工作区空间滑动动画

1. **普通模式切换工作区**（`Super+1..9`、`Super+Ctrl+←/→`、`Super+Shift+1..9` 等）：
   - 由前后工作区序号差判定滑动方向（左/右），通过 `SurfaceProjection` 将旧工作区窗口组冻结并向反方向滑出微缩淡出，同时新工作区窗口组从对侧弹性滑入；连续快速切换时直接清理过期退场并 `Retarget`，零排队延迟。
2. **Overview 态切换 / 新增工作区**：
   - WM 缩放舞台窗口组与 `prism-desktop` 空舞台卡片采用同向空间滑动与 `workspace.switch` 弹簧参数，实现有窗/空窗工作区一致的横向空间连续感。
3. **实机压测与验收**：
   - 在 `m@192.168.137.109`（`tty8` Intel GLES2 `1920×1080`）完成菜单、弹框、空工作区、时钟跳动、工作区连续切换 60 FPS 与零错误日志验收，并同步保持 ARM64 交叉编译通过。

---

## 5. 阶段 4：Topbar 插件文字滚动与原生 `Text.textMotion` 字形级动效引擎

### 5.1 架构边界与插件解耦原则
- `prism-topbar` 是纯插件驱动壳层，严禁硬编码时钟特化槽位或展开 `ch0..ch7`。
- 协议层（`prism.shell` [shell.pidl](../prism/protocols/idl/shell.pidl)）仅声明纯语义枚举 `TextMotion`（`None = 0`、`NumericRoll = 1`、`CrossSlide = 2`）及 `ShellItem::label_motion`，由各插件自行声明（`system.clock` 设 `NumericRoll`、`system.ai` 设 `CrossSlide`、其余默认 `None`；通知计数角标在 Topbar UI 直接使用 `.numericRoll`）。

### 5.2 Lumen 声明与 HarfBuzz `tnum` 等宽数字
- Lumen `Text` 新增 `textMotion: .none | .numericRoll | .crossSlide` 属性，允许通过 `motion (text): "<token>"` 显式绑定动效曲线（引擎不硬编码任何 fallback 曲线名）。
- 当 `textMotion == .numericRoll` 时，`Style::BuildFontSpec()` 自动置位 `FontSpec::tabular_figures = true`：
  - `TextShaper` 向 HarfBuzz `hb_shape` 传入 OpenType `tnum` 特性，消除比例字体下数字变更导致的居中水平抖动；
  - `TextLayoutCache` 缓存键纳入 `tabular_figures`，保证比例排版与等宽数字排版严格隔离。

### 5.3 零额外节点、零 `saveLayer` 的字形级 `TextTransition` 引擎
- **零拷贝旧字形捕获**：在 `Scene::ApplyNodePatches` 与 `AdoptTransitionsFrom` 检测到 `Kind::Text` 文本变更（单行短文本 ≤ 32 字节、非换行、且已声明非瞬时 `motion (text)`）时，直接共享旧节点的 `std::shared_ptr<const ShapedText>` 启动单条 `ScalarTimeline`（`0 → 1`），零额外 Scene 节点、零 `ExitGhost` 离屏树、零祖先 Skia 缓存失效。
- **单 Pass 平铺绘制**：在 `DisplayListBuilder` 绘制 `TextVisual` 时，对 `node.bounds` 施加局部 `PushClipRect`：
  - **`.numericRoll`**：基于 HarfBuzz `clusters` 做 O(L) 右对齐逐字 diff——未变字符原位绘制，仅变化字符统一向上滚入（旧字形 `-dy` + 淡出，新字形 `+dy → 0` + 淡入）；直接修改 `DrawGlyphRun` 的字形 `origin.y` 与 `color.a`，**零 Skia `PushOpacity` `saveLayer` 开销**；遇到合字/多 run/复杂脚本自动安全退化为 `.crossSlide`。
  - **`.crossSlide`**：整段旧字形轻幅上移淡出、新字形自下淡入，高频更新原地覆写单份旧字形，内存严格 O(1) 有界。
