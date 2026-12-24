# Prism OS 全局快捷键注册与分发子系统设计规范（`prism.shortcuts`）

## 1. 背景与目标

在早期原型阶段，`prism-wm/src/wm/wlr_server_input.cpp` 直接将窗口管理快捷键、工作区总览键以及不属于 WM 职责的 `Super+Space`（AI Lens，通过 `LayoutSnapshot::ai_lens_toggle_seq` 透传）硬编码在键盘输入回调中。这种做法存在四个系统级缺陷：

1. **职责越界**：`prism-wm` 被迫感知 AI Lens、媒体键、截屏、锁屏等上层外壳与应用业务。
2. **扩展封闭**：应用和系统插件无法在运行时自主注册、取消或接收全局热键回调。
3. **冲突不可控**：无统一仲裁中心，无法检测键位冲突、执行安全隔离（禁止三方应用劫持系统热键或普通打字键），也无法支持设置页统一展示和自定义改键。
4. **上下文割裂**：常规桌面、工作区总览（Overview）、未来锁屏（LockScreen）的按键作用域缺少统一的数据模型。

本规范建立 Prism OS 标准的 **“应用注册 → `prismd` 仲裁与持久覆写 → `prism-wm` 零延迟 O(1) 拦截匹配 → 本地执行或精准回调路由”** 全局快捷键子系统。

---

## 2. 三层架构与职责边界

```text
+------------------------------------------------------------------------------+
| Layer 3: 注册者与消费者（动态总线注册 / manifest 静态声明）                    |
|   prism-dock (Super+Space AI Lens, Super+A App Center)                       |
|   prism-desktop (Super+W Wallpaper Picker)                                   |
|   prism-shell-plugins (XF86Audio*, Super+Shift+D DND)                        |
|   demo_settings (键盘快捷键查询/改键) / 三方应用 (shortcuts.bind)              |
+------------------------------------+-----------------------------------------+
                                     | prism::app::MessageBus (prism.shortcuts)
                                     v
+------------------------------------------------------------------------------+
| Layer 2: 仲裁与注册中心 — prism.shortcuts（prismd 内置核心服务）               |
|   • 能力与作用域校验（peer_authority + manifest capabilities）                |
|   • 优先级仲裁（CompositorReserved > SystemShell > AppGlobal）                |
|   • 用户自定义覆写持久化（shortcuts.db / SqliteStore WAL）                    |
|   • 客户端断连自动回收动态绑定，杜绝僵尸热键                                   |
|   • 生成编译后生效键表 CompiledTableSnapshot 推送至 prism-wm                  |
|   • 接收 prism-wm 上报的 Triggered 事件并精准路由给对应注册者回调              |
+------------------------------------+-----------------------------------------+
                                     | 非阻塞 UDS (wl_event_loop, SO_PEERCRED)
                                     | PeerTrustTier::TrustedCompositor
                                     v
+------------------------------------------------------------------------------+
| Layer 1: 唯一可信按键拦截器 — prism-wm（WlrShortcuts，数据驱动 O(1) 匹配）     |
|   • 启动即加载 Builtin WM Fallback 表（断连 prismd 时基础 WM 操控仍可用）      |
|   • 连上 prismd 后以 prism.wm 身份注册全部原生动作，并订阅 WatchTable         |
|   • 按键命中 CompositorLocal：当帧 0ms 本地执行（零 IPC 往返）                 |
|   • 按键命中 DaemonDispatch：标记 consumed_keys 防泄漏，非阻塞上报 Triggered  |
+------------------------------------------------------------------------------+
```

### 关键架构决策（已定稿）

1. **`prism-wm` 直连 `prismd`**：会话启动顺序保证 `05-prismd` 先于 `10-wm`。`prism-wm` 在现有 `wl_event_loop` 上复用 `prism::svc::UdsConnection` 非阻塞直连 `prismd`，通过 `SO_PEERCRED` 识别为 `PeerTrustTier::TrustedCompositor`（授予 `shortcuts.compositor` 与 `shortcuts.system` 能力）。不经 `prism-launcher` 中转，单跳延迟 < 0.2ms。
2. **WM 原生快捷键统一纳管 + 本地 0ms 执行**：`prism-wm` 仍保有内置兜底表，但连上 `prismd` 后将全部 WM 原生动作（切焦/交换/分屏/全屏/关窗/切工作区/移工作区/总览开关与总览上下文导航）以 `prism.wm` 身份注册进 `prism.shortcuts`。用户改键后通过 `WatchTable` 下发至 WM，命中时仍直接本地执行，零额外延迟。
3. **单一现行契约清理**：按 [RELEASE_POLICY.md](RELEASE_POLICY.md) 要求，将 `Super+Space` 迁移至 `prism-dock` 动态自注册后，直接移除 `LayoutSnapshot::ai_lens_toggle_seq` 历史补丁字段，不保留兼容层。

---

## 3. 强类型协议契约（`prism/protocols/idl/shortcuts.pidl`）

### 3.1 能力定义（`prism/include/prism/contracts/app_service.h`）

| 能力常量 | 值 | 授予对象 | 用途 |
| --- | --- | --- | --- |
| `PRISM_SVC_CAP_SHORTCUTS_BIND` | `"shortcuts.bind"` | 三方应用 / 外壳 / 插件 | 注册/注销 `AppGlobal` 快捷键并订阅自身 `WatchTriggered` |
| `PRISM_SVC_CAP_SHORTCUTS_SYSTEM` | `"shortcuts.system"` | `prism-wm` / `prism-dock` / `prism-desktop` / `prism-topbar` / `prism-shell-plugins` | 注册 `SystemShell` 作用域快捷键及媒体功能键 |
| `PRISM_SVC_CAP_SHORTCUTS_READ` | `"shortcuts.read"` | `demo_settings` / `prism-mcp` / 系统外壳 | 列出全系统已注册快捷键、当前生效键位与冲突状态 |
| `PRISM_SVC_CAP_SHORTCUTS_MANAGE` | `"shortcuts.manage"` | `demo_settings` / `prism-mcp` | 写入/重置用户自定义覆写（改键/禁用） |
| `PRISM_SVC_CAP_SHORTCUTS_COMPOSITOR` | `"shortcuts.compositor"` | 仅 `TrustedCompositor`（`prism-wm`） | 订阅编译键表 `WatchTable`、拉取 `GetCompiledTable`、上报 `ReportTriggered` |

### 3.2 核心枚举与结构

- **`ModifierMask`（`u32` 位掩码）**：
  - `Shift = 1 << 0`、`Ctrl = 1 << 1`、`Alt = 1 << 2`、`Super = 1 << 3`（忽略 CapsLock / NumLock / Mod2 状态）。
- **`TriggerMode`（`u8`）**：
  - `OnPress = 0`（默认）、`OnRelease = 1`、`OnRepeat = 2`（支持长按连发，如音量/亮度调节）。
- **`ShortcutContext`（`u8`）**：
  - `Global = 0`（全局桌面态）
  - `Overview = 1`（工作区缩放总览态专属，优先于 `Global` 匹配）
  - `LockScreen = 2`（锁屏态放行键）
- **`ShortcutScope`（`u8`）**：
  - `AppGlobal = 0` < `SystemShell = 1` < `CompositorReserved = 2`
- **`RouteKind`（`u8`）**：
  - `CompositorLocal = 0`（由 `prism-wm` 本地执行的原生动作，携带强类型 `WmActionKind` + `action_arg`）
  - `DaemonDispatch = 1`（由 `prism-wm` 消费后上报 `prism.shortcuts` 路由到注册方）
- **`WmActionKind`（`u16` 强类型枚举，杜绝 WM 内部字符串比较）**：
  - `None = 0`
  - `FocusLeft / FocusRight / FocusUp / FocusDown`
  - `SwapLeft / SwapRight / SwapUp / SwapDown`
  - `SwitchWorkspacePrev / SwitchWorkspaceNext / SwitchWorkspaceIndex / MoveWindowWorkspaceIndex / CreateWorkspace`
  - `ToggleOverview / ExitOverview`
  - `LayoutSplitV / LayoutSplitH`
  - `ToggleFullscreen / RestoreDesktopGroup / CloseFocused`
- **`KeyCombo`**：
  - `modifiers: u32`
  - `keysym: u32`（规范化后的 XKB keysym：ASCII 字母统一规范为小写 keysym）
  - `trigger: TriggerMode`
  - `context: ShortcutContext`
- **`ShortcutRegistration`**：
  - `shortcut_id: string`（规范命名如 `wm.overview.toggle`、`dock.ai_lens.toggle`）
  - `title: string`、`category: string`（供设置页展示与分组）
  - `default_combo: KeyCombo`
  - `scope: ShortcutScope`
  - `route_kind: RouteKind`
  - `wm_action: WmActionKind`、`wm_arg: i32`
  - `allow_on_lockscreen: bool`
- **`CompiledBinding`（下发给 `prism-wm` 的极简热路径条目）**：
  - `binding_id: u64`（daemon 分配的单调递增句柄）
  - `combo: KeyCombo`
  - `route_kind: RouteKind`
  - `wm_action: WmActionKind`、`wm_arg: i32`
  - `allow_on_lockscreen: bool`

### 3.3 服务方法与事件主题

| 类型 | 名称 | Wire 名 | 能力门禁 | 说明 |
| --- | --- | --- | --- | --- |
| Method(1) | `Register` | `shortcuts.register` | `shortcuts.bind`（`SystemShell`+ 需 `shortcuts.system`） | 批量或单条注册动态快捷键；返回注册状态与冲突归属 |
| Method(2) | `Unregister` | `shortcuts.unregister` | `shortcuts.bind` | 注销调用方拥有的快捷键 |
| Method(3) | `List` | `shortcuts.list` | `shortcuts.read` | 列出全部已注册快捷键、当前生效键位、覆写与冲突状态 |
| Method(4) | `SetOverride` | `shortcuts.set_override` | `shortcuts.manage` | 持久化用户自定义改键或禁用，立即重编译并推送键表 |
| Method(5) | `ResetOverride` | `shortcuts.reset_override` | `shortcuts.manage` | 清除用户覆写，恢复默认键位 |
| Method(6) | `GetCompiledTable` | `shortcuts.get_compiled_table` | `shortcuts.compositor` | `prism-wm` 拉取当前生效键表快照 |
| Method(7) | `ReportTriggered` | `shortcuts.report_triggered` | `shortcuts.compositor` | `prism-wm` 上报命中的 `DaemonDispatch` 热键，触发精准回调路由 |
| Topic(1) | `WatchTable` | `shortcuts.table_events` | `shortcuts.compositor` | 键表修订号递增时向 `prism-wm` 推送最新编译键表 |
| Topic(2) | `WatchTriggered` | `shortcuts.triggered_events` | `shortcuts.bind` | 向注册者推送其拥有的热键触发回调事件 |
| Topic(3) | `WatchRegistry` | `shortcuts.registry_events` | `shortcuts.read` | 通知设置页/观察者注册表变动 |

---

## 4. 安全隔离与冲突仲裁规则

1. **三方应用禁劫持普通打字键**：当 `scope == AppGlobal` 时，校验 `combo.modifiers != 0` 或 `keysym` 属于标准功能/媒体键（`F1..F24`、`Print`、`XF86*`）。否则直接返回 `InvalidArgument`。
2. **作用域优先级保护**：
   - `AppGlobal` 不得抢占已生效的 `SystemShell` 或 `CompositorReserved` 键位；冲突时新注册项以 `Status::Conflict` 入表（`active = false`、`conflict_owner = <占用者 shortcut_id>`），不破坏现有系统热键。
   - 用户显式通过 `SetOverride` 改键时，除 `CompositorReserved` 紧急键外允许重绑，并实时更新冲突标记与编译键表。
3. **零泄漏按键吞噬**：`prism-wm` 命中任何生效热键（`CompositorLocal` 或 `DaemonDispatch`）时，在 `binding->consumed_keys[keycode]` 标记消费，确保 `Press` 及其配对 `Release` 均不会转发给当前 Wayland 聚焦表面；且 `TriggerMode::OnPress` 忽略自动重复帧，仅 `TriggerMode::OnRepeat` 允许连发。
4. **生命周期自动清理**：客户端断开 UDS 时，`PrismDaemon::RemoveClient` 触发 `ShortcutsService::OnClientDisconnected(client_id)`，立刻移除该客户端注册的动态条目、重新编译键表并向 `prism-wm` 推送增量快照。

---

## 5. 分阶段实施计划

- **Phase 1：协议与 `prismd` 仲裁核心**
  - 定义 `shortcuts.pidl`、能力常量、`PeerTrustTier::TrustedCompositor`；
  - 实现 `prism/svc/shortcuts_service.cpp`（注册、冲突仲裁、`SqliteStore` 覆写持久化、编译键表推送、触发路由、断连回收），并在 `PrismDaemon::RegisterCoreModules()` 注册。
- **Phase 2：`prism-wm` 数据驱动热键引擎**
  - 实现 `prism/src/wm/wlr_shortcuts.{hpp,cpp}`（Builtin Fallback 表、O(1) 哈希匹配、非阻塞 `UdsConnection` 挂入 `wl_event_loop`、断线重连、`prism.wm` 批量注册、`WatchTable` 同步、`ReportTriggered` 上报）；
  - 重构 `WlrServer::HandleKeyboardKey` 彻底消灭硬编码 `if/else` 键位与 `HandleOverviewKey` 硬编码分支，改为查表分派 `WmActionKind` / `DaemonDispatch`。
- **Phase 3：应用自注册迁移与历史债清理**
  - 彻底删除 `LayoutSnapshot::ai_lens_toggle_seq`（跨 `app_control.h`、`layout_snapshot`、`module_control`、`wlr_server`）；
  - `prism-dock` 自注册 `Super+Space`（切换 AI Lens）与 `Super+A`（切换 App Center）并回调弹出对应浮层；
  - `prism-desktop` 自注册 `Super+W`（切换壁纸选择器）；
  - `prism-shell-plugins` 自注册 `XF86AudioRaiseVolume` / `XF86AudioLowerVolume` / `XF86AudioMute`（音量步进与静音）与 `Super+Shift+D`（勿扰开关）。
- **Phase 4：规范审查、双架构编译与 Intel GLES2 真机实测验收**
  - `clang-format-19` + `check-code-style.py`（所有生产文件 ≤ 800 行，零修改 `tests/`）；
  - WSL x86_64 + ARM64 顺序 `-j4` 零告警编译；
  - Intel GLES2 真机验证 `Super+Tab`（WM 本地）、`Super+Space`（Dock AI Lens 回调弹出）、`Super+W`（Desktop 壁纸选择器回调弹出）、`Super+Shift+D`（Shell Plugin DND 回调）、冲突拒绝与断连自动回收。
