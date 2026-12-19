# Prism MCP 协议接入与 AI 协作规范（`prism-mcp` v1）

> **状态**：v1b 完整基线（独立 C++20 `stdio` JSON-RPC 2.0 MCP Server + `prism-app-host` 非阻塞语义检查/动作注入/热重载 + Wayland `wlr-screencopy` 视觉截屏）  
> **前置基线**：Stage 2.3.5（`prism_svc` / `prismd` / `prism.broker`）、Stage 2.4（全部 7 个应用迁移至 Lumen + `prism_backend_sdk`）  
> **设计目标**：让任何**从未接触过 Prism 的外部 AI** 在接入 MCP 后 10 秒内看懂系统、用对指令、每一步操作都获得确定性回读结果，且绝不破坏 Prism 60fps 前端渲染管线与 Broker 权限边界。

---

## 1. 产品定位与四条核心设计原则

对标 Blender MCP、Playwright MCP 与 Figma MCP 的最佳实践，Prism MCP 确立四条产品铁律：

1. **零基础自引导（Zero-Knowledge Onboarding）**
   - 把“上手说明书”直接内嵌进 MCP 协议本身，而不是散落在外部文档中：
     - **`initialize` 指令（Server Instructions）**：握手时立即告知 AI 遵守 **Observe → Act → Verify** 三步法与入口工具名。
     - **`Resources`**：内置 `prism://guide/quickstart`、`prism://guide/lumen-dsl`、`prism://guide/recipes`、`prism://desktop/state`、`prism://services/catalog`。
     - **`Prompts`**：内置 `diagnose_desktop`、`operate_app`、`author_lumen_ui`、`configure_system` 四套标准工作流模板。
     - **工具兜底（`prism_read_guide`）**：兼容仅暴露 MCP `tools` 而不展示 `resources` 的 AI 客户端，确保任意客户端都能翻阅手册。
2. **每一步必有确定结果（Deterministic Result Envelope）**
   - 拒绝只返回 `{"ok": true}` 或裸抛底层异常。所有工具统一返回结构化信封：
     - 成功：`ok: true`、`action`、`summary`、`verified`、`result`（含实际回读状态）、`next_suggested_tools`（面包屑引导）。
     - 失败：`ok: false`、`action`、`error { code, message, recoverable, fix_hint }`（明确错误类型与自愈修复建议）。
3. **进程解耦、零干扰 60fps 渲染**
   - `prism-mcp` 是独立轻量的 C++20 桥接进程（零 Qt、零 Wayland/Skia 依赖，冷启动 `< 15 ms`），通过标准本地通道与桌面交互；即使 AI 高频调用或 `prism-mcp` 异常退出，绝不阻塞或拖垮 `prism-wm`、`prism-launcher` 与 `prism-app-host`。
4. **一源双出、权限不绕过**
   - 所有后端能力经由 `prismd` UDS 总线调用，以独立身份（默认 `app_id = "prism.mcp.agent"`）通过 `prism.broker` 鉴权。
   - 默认权限采用**最小安全集合**：只读能力全开（`broker.inspect` / `settings.read` / `fs.read` / `system.info` / `apps.read`）+ 沙箱写入（`settings.write` 仅限 `app.prism.mcp.agent.*`、`fs.write` 仅限沙箱根目录）；高危全局系统设置修改（`system.settings.write`）必须显式传入 `--allow-system-write` 才授予。

---

## 2. 系统拓扑与通道复用

```mermaid
flowchart LR
    AI["外部 AI 客户端 / Stage 3 System AI"] <-->|"MCP JSON-RPC 2.0 (stdio)"| MCP["prism-mcp (纯动态路由网关 / 零业务硬编码)"]

    MCP <-->|"UDS 原生 Provider (transport: uds)"| Capture["prism-captured (单点 Wayland 截帧合并 + 并行编码落盘)"]
    MCP <-->|"UDS 原生 Provider (transport: uds)"| Input["prism-inputd (虚拟键鼠输入 + 持久化 Wayland 剪贴板)"]
    MCP <-->|"dlopen 执行插件 (prism_mcp_prismd.so)"| Prismd["prismd (settings / fs / system / apps / broker)"]
    MCP <-->|"dlopen 执行插件 (prism_mcp_wm.so)"| WM["prism-wm & prism-launcher (窗口树 / 布局 / 启动 / 主题)"]
    MCP <-->|"dlopen 执行插件 (prism_mcp_app_host.so)"| Host["prism-app-host (语义树快照 / TypedAction / 热重载)"]
    MCP <-->|"dlopen 执行插件 (prism_mcp_lumen.so)"| Prismc["prism_lumen (Lumen 语法/类型/IR 静态校验)"]
```

---

## 3. MCP 协议能力清单（v1a）

- **协议版本**：`2024-11-05`
- **传输方式**：`stdio`（换行分隔 JSON-RPC 2.0；`stdout` 严格仅输出 JSON-RPC 帧，诊断日志一律走 `stderr`）

### 3.1 内置 Resources

| URI | MIME | 说明 |
| --- | --- | --- |
| `prism://guide/quickstart` | `text/markdown` | 1 页纸小白入门指南：架构概念、三步法、工具速查表与实战范例 |
| `prism://guide/lumen-dsl` | `text/markdown` | Lumen `.prism` 语法与约束速查（控件、状态、动作、Preset、常见陷阱） |
| `prism://guide/recipes` | `text/markdown` | 高频端到端操作剧本（启动应用、布局控制、配置读写、UI 校验） |
| `prism://desktop/state` | `application/json` | 实时聚合的桌面状态（输出、窗口树、当前主题、已安装应用与服务摘要） |
| `prism://services/catalog` | `application/json` | 从 `prismd` `broker.list_services` 动态获取的全部服务、方法、入参/出参 schema 与风险等级 |

### 3.2 内置 Prompts

| Prompt 名称 | 参数 | 适用场景 |
| --- | --- | --- |
| `diagnose_desktop` | 无 | 一键巡检桌面输出、窗口树、主题、`prismd` 与硬件状态 |
| `operate_app` | `app_id`, `goal` | 启动/定位目标应用并按验证闭环完成操作 |
| `author_lumen_ui` | `app_name`, `requirement` | 指导 AI 查阅 Lumen 语法卡并产出一次通过 `prism_lumen_validate` 的 `.prism` UI |
| `configure_system` | `setting_goal` | 安全检查可用域、写入配置并回读验证 |

### 3.3 核心 Tools（22 个高内聚工具）

| 分组 | Tool 名称 | 风险 | 功能与确定性验证方式 |
| --- | --- | --- | --- |
| **自引导** | `prism_read_guide` | Low | 读取内置手册（`quickstart` / `lumen-dsl` / `recipes`），兼容不暴露 Resources 的客户端 |
| **全局感知** | `prism_get_overview` | Low | **首选入口**：单次调用返回显示器、窗口树、WM 实时状态/FPS、主题、已安装应用、运行中可自省应用清单、`prismd` 连接与服务数 |
| | `prism_list_services` | Low | 动态列出 `prismd` 全部注册服务及各方法 schema、权限与风险等级 |
| | `prism_get_window_tree` | Low | 查询 `prism-wm` 输出信息、实时状态与递归工作区/窗口树 |
| | `prism_capture_screenshot` | Low | 向单点守护进程 `prism-captured` 发起非阻塞 UDS 截屏请求（16ms 并发帧合并 + 并行编码存储池，`prism-mcp` 保持零 Wayland/零 `libpng` 依赖）；默认 `delivery="file"` + `format="auto"`（直写 FD 无压缩 `png_fast`，自动滚动保留 8 张），可选 `png`/`jpeg`（`libturbojpeg` 可插拔）与 `inline`/`both` |
| | `prism_system_info` | Low | 调用 `prism.system` 查询 CPU/内存/运行时间与主机信息 |
| **桌面控制** | `prism_launch_app` | Low | 通过 `prism-launcher` 启动应用，同步等待 `FirstPresented`（或 `Activated`）并返回 `instance_id`、PID 与验证状态 |
| | `prism_window_control` | Low | 统一控制窗口焦点、交换、工作区、移动窗口到工作区（`move_workspace`）、布局模式（`splith`/`splitv`）、全屏、关闭窗口（`close`）及主题/明暗切换；`focus`/`close`/`move_workspace`/`fullscreen` 支持通过 `node_id`、`instance_id` 或 `app_id` 精准指定目标窗口 |
| **通用输入与剪贴板** | `prism_input_pointer` | Medium | 通过单点守护进程 `prism-inputd`（`zwlr_virtual_pointer_v1`）注入虚拟指针移动、单击、双击、按住/释放与滚轮滚动 |
| | `prism_input_keyboard` | Medium | 通过 `prism-inputd`（`zwp_virtual_keyboard_v1`）注入 ASCII 文本输入、命名按键与组合快捷键（`ctrl`/`alt`/`shift`/`super`） |
| | `prism_clipboard_get` | Low | 通过 `prism-inputd`（`zwlr_data_control_v1`）读取当前 Wayland 会话剪贴板 UTF-8 文本（上限 1 MiB） |
| | `prism_clipboard_set` | Medium | 通过 `prism-inputd` 写入并持久化托管 Wayland 剪贴板内容，供任意应用粘贴（上限 1 MiB） |
| **应用内交互** | `prism_inspect_app_ui` | Low | 通过 `prism-app-host` 受控 UDS 通道读取运行中 Lumen 应用的实时语义树（`a11y`）、状态槽值与可调 `actions` 签名 |
| | `prism_invoke_app_action` | Medium | 向运行中 Lumen 应用注入强类型 `TypedAction`（含参数类型/数量校验），在主线程刷新并返回前后 `state_revision` 与最新快照 |
| | `prism_lumen_hot_reload` | Medium | 对运行中 Lumen 应用热重载内联 `.prism` 源码或磁盘文件，保留实时 `StateStore`，语法或槽位类型冲突时原子回滚旧 UI |
| **后端服务** | `prism_settings_get` | Low | 从 `prism.settings`（SQLite WAL）读取配置键 |
| | `prism_settings_set` | Medium | 写入配置键并自动回读校验；默认受域隔离保护（`system.*` 需 `--allow-system-write`） |
| | `prism_fs_list` | Low | 列出应用沙箱内目录内容 |
| | `prism_fs_read` | Low | 读取应用沙箱内文本文件（自动拒绝路径穿越） |
| | `prism_fs_write` | Medium | 原子写入应用沙箱内文本文件，返回实写字节数 |
| **Lumen 校验** | `prism_lumen_validate` | Low | 调用 `prism_lumen` 校验内联 `.prism` 源码或文件路径，返回 IR/缓存块摘要、编译出的 `slots`/`actions` 契约清单或精准行列号错误 |
| **通用扩展** | `prism_call_service` | Medium | 按 `service_id` + `method_id` + JSON DTO 负载调用 `prismd` 任意已发现服务（前向兼容 Stage 2.5 音视频/网络） |

---

## 4. 统一结果信封契约

所有 `tools/call` 的文本内容均为规范 JSON（同时遵循 MCP `isError` 标志）：

```json
{
  "ok": true,
  "action": "prism_launch_app",
  "summary": "Launched 'prism_notepad' (instance=5, pid=17499).",
  "verified": true,
  "result": {
    "app_id": "prism_notepad",
    "instance_id": 5,
    "pid": 17499,
    "milestone": "FirstPresented"
  },
  "next_suggested_tools": [
    "prism_get_window_tree() to inspect updated tiling coordinates",
    "prism_window_control(op='fullscreen') to expand the focused window"
  ]
}
```

失败时统一给出可自愈提示：

```json
{
  "ok": false,
  "action": "prism_settings_set",
  "verified": false,
  "error": {
    "code": "permission_denied",
    "message": "Permission denied: Broker rejected write to 'system.theme.id'.",
    "recoverable": true,
    "fix_hint": "Sandboxed settings use 'app.prism.mcp.agent.*'; system.* writes require launching prism-mcp with --allow-system-write."
  }
}
```

---

## 5. 快速接入配置

### CLI 参数与动态 Provider 目录（零硬编码 / 免重编译热更新）
`prism-mcp` 本体是**零业务依赖的纯协议网关**，启动时自动加载：
- 网关基础配置：`share/prism/mcp/gateway.json`、`instructions.md`、`guides/{quickstart,recipes}.md`
- 后端动态 Provider 包：`share/prism/mcp/providers/<domain>/manifest.json`（前端声明 + 指南/Prompt）以及对应执行面：
  - `transport: "uds"`（如 `capture`）：由独立守护进程直接响应 `mcp_invoke` / `mcp_overview`，零 `.so` 胶水；
  - `transport: "plugin"`（如 `prismd`、`wm`、`app_host`、`lumen`）：同目录附带由后端模块编译的 `prism_mcp_<domain>.so`（稳定 C ABI `prism_mcp_provider_entry`）。
- 更新任意文案、schema、指南或新增独立后端 Provider 无需修改或重编 `prism-mcp`。

```bash
prism-mcp \
  [--resources-dir /usr/share/prism/mcp] \
  [--providers-dir /usr/share/prism/mcp/providers] \
  [--config key=value] \
  [--svc-socket /run/user/1000/prismd.sock] \
  [--wm-socket /run/user/1000/prism-ipc.sock] \
  [--launch-socket /run/user/1000/prism/launcher.sock] \
  [--inspect-dir /run/user/1000/prism/inspect] \
  [--capture-socket /run/user/1000/prism/capture.sock] \
  [--app-id prism.mcp.agent] \
  [--allow-system-write]
```

### MCP 客户端配置示例（Antigravity / Claude Desktop / Cursor）
```json
{
  "mcpServers": {
    "prism": {
      "command": "/usr/bin/prism-mcp",
      "args": [],
      "env": {
        "XDG_RUNTIME_DIR": "/run/user/1000"
      }
    }
  }
}
```

---

## 6. 演进路线（v1a → v1b → Stage 3）

- **v1a（已完成）**：`prism-mcp` 独立 C++20 stdio Server、外置自引导手册/Resources/Prompts、14 个基础 Tools（`prismd` 全量 Phase A 服务、`prism-wm`、`prism-launcher`、`prismc` 静态校验）。
- **v1b 第一阶段（已完成）**：在 `prism-app-host` 增加零空转开销的非阻塞本地 UDS 检查口，补齐 `prism_inspect_app_ui`、`prism_invoke_app_action`、`prism_window_control` 的 `close`/`move_workspace` 及 `prism_lumen_validate` 契约元数据输出。
- **v1b 第二阶段（当前已实现）**：补齐 `prism_lumen_hot_reload`（保留 `StateStore`、冲突原子回滚）、`prism_capture_screenshot`（非阻塞 Wayland `wlr-screencopy` + `libpng` 返回 MCP `image` 内容块）与 `prism_get_overview` 运行中可自省实例清单 + WM 实时状态/FPS 汇总。
- **Stage 3（AIOS 原生融合）**：复用同一份 `prism.broker` 契约注册表，由系统级 Agent 直接托管与策略审批。
