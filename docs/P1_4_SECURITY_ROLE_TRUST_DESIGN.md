# P1-4 OS 外壳角色、全员内核沙箱与可信进程策略设计

> **状态**：已拍板定稿，按 **阶段 A → 阶段 B → 阶段 C** 顺序分阶段实施与 `tty8` 实机验收。
> **遵循原则**：机制与策略彻底分离（Mechanism vs. Policy）、最小权限原则（Least Privilege）、零硬编码系统角色枚举、单契约演进（无历史兼容垫片）。

---

## 1. 背景与待根治的三大架构痛点

| 痛点 | 现行实现问题 | 根治目标 |
| :--- | :--- | :--- |
| **1. `prismd` 写死兄弟二进制与角色枚举** | `prismd_main.cpp` 写死 5 个兄弟二进制与 5 个 `--*-bin` 参数；`PeerTrustTier` 与 `daemon_server.cpp` 硬编码 `app_id` 与能力列表 | 外部声明式策略目录 `/usr/share/prism/svc/trust.d/*.json` + 纯 Capability 鉴权，彻底删除 `PeerTrustTier` |
| **2. `App / System` 二元沙箱（`System` 裸奔）** | `process_sandbox.cpp` 对 `SandboxProfile::System` 仅设 `PR_SET_NO_NEW_PRIVS`，跳过全部 NS/Landlock/Seccomp 与环境清洗；`authority_client.cpp` 还隐式赋予 `prismd privileged = true` | 废除 `System` 裸奔分支，所有托管应用（含 Topbar/Dock/Desktop）强制进入内核沙箱；以 `AppTrustDomain` 与细粒度 capabilities 替代 `privileged` 超级通行证 |
| **3. `WindowRole` 写死 4 枚举** | `contracts::WindowRole` 仅有 `Toplevel/Desktop/TopBar/Dock`，WM 内 `int shell_role` 魔数分支散落 15+ 文件，缺少 `overlay_tree_` 与动态独占区 | 引入正交 `ShellSurfaceSpec`（`SurfaceLayer` + `Anchor` + 几何/独占区 + `ShellPolicyFlags`）随 `ShellPermit` 下发，WM 内零角色硬编码 |

---

## 2. 阶段 A：`prismd` 外部信任策略（`trust.d/*.json`）与纯 Capability 鉴权

### 2.1 策略目录与 Schema

- 默认路径：相对于 `prismd` 可执行文件自动定位 `<bin_dir>/../share/prism/svc/trust.d`（覆盖 `/usr/share/prism/svc/trust.d` 与构建目录 `build/share/prism/svc/trust.d`），回退 `/usr/share/prism/svc/trust.d`；同时保留单个 `--trust-dir <dir>` CLI 参数（彻底替代原 5 个 `--*-bin` 参数）。
- 每个 `.json` 文件声明一个受信任系统主体（按文件名排序加载，采用 `nlohmann::json` 强类型 DTO 反序列化）：

```json
{
  "principal_id": "prism.portal",
  "executable": "${bin_dir}/prism-portal",
  "capabilities": [
    "service.register_system",
    "fs.grant.mint",
    "shell.provide",
    "settings.read",
    "settings.write",
    "system.settings.write"
  ],
  "lock_context": true
}
```

- **安全边界与防绕过**：
  1. 严格校验每个 `.json` 的规范路径（`canonical`）位于策略目录内部，拒绝符号链接逃逸、非普通文件与超过 64 KiB 的异常文件。
  2. `${bin_dir}` 仅允许展开为 `/proc/self/exe` 的规范父目录；禁止相对路径与 `..`；拒绝重复 `principal_id` 或重复规范 `executable`。
  3. `strict_authority_mode == true` 且加载策略表为空时 fail-closed 启动失败。

### 2.2 新增 Broker 权威能力与纯 Capability 鉴权

在 `prism/include/prism/contracts/app_service.h` 新增两项保留能力（自动加入自声明与 Worker 注册的剥离列表，普通客户端永远无法自声明）：

- `broker.register_worker`（`PRISM_SVC_CAP_BROKER_REGISTER_WORKER`）：仅 `10-launcher.json` 持有，替代 `PeerTrustTier::TrustedAuthority` 判断。
- `broker.set_context`（`PRISM_SVC_CAP_BROKER_SET_CONTEXT`）：仅 `50-mcp.json` 持有（搭配 `"lock_context": false`），替代 `PeerTrustTier::TrustedDevClient` 判断。

全链路鉴权统一退化为能力查表：
- `RegisterWorkerIdentity` / `RevokeWorkerIdentity` → 检查 `broker.register_worker`。
- `ApplyClientContext`（非权威连接）→ 检查 `broker.set_context`，并剥离全部系统保留能力。
- `RegisterDynamicService("prism.*")` → 检查 `session.trusted_principal && HasPeerCapability(service.register_system)`。
- `fs.mint_grant` → 已是纯 `fs.grant.mint` 能力校验。

内置 5 份标准策略文件（`resources/svc/trust.d/`）：
- `10-launcher.json`（`prism.launcher`）
- `20-wm.json`（`prism.wm`）
- `30-portal.json`（`prism.portal`）
- `40-shell-plugins.json`（`prism.shell_plugins`）
- `50-mcp.json`（`prism.mcp`，`lock_context: false`）

---

## 3. 阶段 B：全员内核沙箱化与 `AppTrustDomain` 解耦

### 3.1 废除 `SandboxProfile::System` 裸奔短路

- 所有由 `prism-app-host` 托管的进程（包括 `prism_topbar`、`prism_dock`、`prism_desktop`）**100% 强制执行完整分层内核沙箱**：
  1. 环境变量清洗（清除 `PRISMSOCK`、`PRISM_CAPTURE_SOCKET`、`PRISM_INPUT_SOCKET`、`HOME`、`SSH_AUTH_SOCK`、`DBUS_SESSION_BUS_ADDRESS`）
  2. `User + Mount + IPC + Net` Namespace（除非 manifest 显式允许且获批 `allow_network`）+ `pivot_root` 只读最小根文件系统
  3. `PR_SET_NO_NEW_PRIVS`
  4. 可选 Landlock LSM（与 Mount NS 共享同一只读白名单）
  5. Native `Seccomp-BPF` 系统调用白名单（fail-closed）
- 删除 `SandboxProfile::System` 跳过内核沙箱的短路代码，以结构化 `SandboxPolicy`（如 `allow_network`）按最小维度表达必要放宽，**不再提供关闭内核沙箱的开关**。

### 3.2 `AppTrustDomain` 与 `prismd` 权限解耦

- 由 `prism-launcher` 根据包安装源判定不可伪造的 **`AppTrustDomain`**：
  - `SystemPackage`：位于只读系统注册目录（`/usr/share/prism/apps` 或 launcher 显式 `--system-apps-root`）。
  - `UserPackage`：用户目录或三方安装目录。
- 仅 `SystemPackage` 获准申请受保护能力（`shell.host`、`shortcuts.system`、`system.settings.write`、`apps.launch` 等）及 `shell` 外壳规格；`UserPackage` 即使在 `manifest.json` 中自声明也会被 launcher 拒绝或裁剪。
- **删除 `authority_client.cpp` 中 `req.privileged = (granted == System)`**：`prismd` 对托管 Worker 一律以 `privileged = false` 注册，所有受保护接口全部按已授细粒度 `capabilities` 放行。
- 同步排查并收口三大外壳（`prism_desktop` 壁纸加载、`prism_dock` 图标/应用列表、`prism_topbar` 布局控制），确保其在完整 Mount+Net NS + Seccomp 下零宿主机路径直读残留。

---

## 4. 阶段 C：WM `ShellSurfaceSpec` 取代 4 枚举 `WindowRole`

### 4.1 正交原语定义（`prism/contracts/`）

- **`SurfaceLayer : uint8_t`**：
  - `Background = 0`（`background_tree_`，桌面画布）
  - `Normal = 1`（`windows_tree_`，普通应用平铺/浮窗）
  - `Chrome = 2`（`chrome_tree_`，顶栏、Dock、侧栏）
  - `Overlay = 3`（新增 `overlay_tree_`，锁屏、OSD、全局悬浮面板，位于 `chrome_tree_` 与普通全屏窗口之上）
- **`ShellAnchor : uint8_t`**（位掩码）：`None = 0`, `Top = 1`, `Bottom = 2`, `Left = 4`, `Right = 8`。
- **`ShellExclusiveEdge : uint8_t`**：`None = 0`, `Top = 1`, `Bottom = 2`, `Left = 3`, `Right = 4`。
- **`ShellPolicyFlags : uint32_t`**（位掩码）：
  - `HideInFullscreen = 1 << 0`
  - `HideInImmersive = 1 << 1`
  - `RecoveryReveal = 1 << 2`
  - `LayoutControl = 1 << 3`
  - `MenuAnchor = 1 << 4`
  - `NoFocus = 1 << 5`
  - `SingletonSlot = 1 << 6`
- **`ShellSurfaceSpec`**：
  - `uint64_t slot_key`（稳定槽位哈希，仅用于单实例互斥与主题几何更新定位）
  - `SurfaceLayer layer`
  - `uint8_t anchor`
  - `uint16_t width`, `uint16_t height`（`0` 表示沿锚定边自动拉伸；含阴影外溢像素）
  - `ShellExclusiveEdge exclusive_edge`, `uint16_t exclusive_thickness`
  - `uint32_t policies`

### 4.2 声明式驱动与主题联动

- 外壳应用在 `manifest.json` 中以 `"shell"` 对象声明外壳规格（支持直接引用主题数值 Token，如 `"height_token": "shell_top_height"`、`"bleed_token": "shell_top_shadow_bleed"`、`"width_token": "dock_width"`）。
- `prism-launcher` 结合当前 `ThemeSnapshot` 将 `"shell"` 解析为纯数值 `ShellSurfaceSpec`，随 `ShellPermit` 下发给 `prism-wm`；主题切换时同步更新各活跃外壳的已解析 `ShellSurfaceSpec`。
- `prism-wm` 彻底移除 `int shell_role` 与 `ShellRect(int role)`：
  - `WlrXdgView` 直接持有 `std::optional<contracts::ShellSurfaceSpec> shell_spec`。
  - `WorkArea()` 遍历所有活跃 `shell_spec` 累加四边 `exclusive_thickness`。
  - 所有可见性、手势唤醒、`LayoutControl` 鉴权、Overview 权限与菜单投影全部读取 `shell_spec->policies` 位标志，实现 WM 内零具体外壳角色硬编码。

---

## 5. 分阶段实施与验收计划

1. **阶段 A**：`prismd` `trust.d/*.json` + 纯 Capability 鉴权 → OS 自审 → x86_64 编译 → `tty8` 实机验证 → 提交。
2. **阶段 B**：全员内核沙箱化 + `AppTrustDomain` 解耦 + 三大外壳沙箱零回归排查 → OS 自审 → x86_64 编译 → `tty8` 实机验证 → 提交。
3. **阶段 C**：`ShellSurfaceSpec` + `overlay_tree_` + `manifest.json` `"shell"` 声明 + 主题联动 → OS 自审 → x86_64 + ARM64 编译 → `tty8` 实机全链路验证 → 提交（`5f5f3db`）。
4. **阶段 D（原生 Wayland `zwlr_layer_shell_v1` 终极解耦）**：
   - 引入标准 `wlr-layer-shell-unstable-v1`（v4）协议；`prism-wm` 原生启用 `wlr_layer_shell_v1_create(display, 4)` + `wlr_scene_layer_surface_v1_create/configure`，将 `layer_surfaces_` 与 `xdg_views_` 在数据结构和生命周期上彻底分离，并按 `background_tree_ < bottom_tree_ < windows_tree_ < chrome_tree_ < overlay_tree_ < hud_tree_` 完整支持四层叠放。
   - `WlrServer::FilterGlobal` 按 PID + `WmCapabilityFlags::LayerSurface` 门控 `zwlr_layer_shell_v1`，杜绝三方沙箱应用伪造系统图层。
   - `prism-launcher` 彻底移除 `ShellPermitGuard`、`ShellSurfaceSpec`、`UpdateShellSpec`、`BootstrapShell` 与 `IsShell()`，改为加载 `/usr/share/prism/session/autostart.d/*.json` 并仅下发 3-bit `WmCapabilityFlags`（`wm.layer_surface` / `wm.layout_control` / `wm.workspace_control`）。
   - `prism-app-host` 与 `WaylandWindow`/`WaylandPopup` 客户端直连 `zwlr_layer_shell_v1`：根据 `manifest.json` 的 `"layer"` 与当前 `ThemeSnapshot` 直接协商图层尺寸、锚点、独占保留区与弹窗挂载，主题切换时直接经 Wayland 协议更新。
