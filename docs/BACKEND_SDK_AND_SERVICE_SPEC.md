# Prism 后端服务总线与声明式协议规范（`prism_svc` / `prismd` / `prism_app_ipc` / `.pidl`）

> **状态**：现行权威契约（Pre-release 单一开发契约，覆盖 P0-1 ~ P0-4 全量落地状态）  
> **适用约束**：遵守 [CODING_STYLE.md](CODING_STYLE.md) 与 [RELEASE_POLICY.md](RELEASE_POLICY.md)（C++20、无 Qt、无 `goto`、生产单文件 ≤ 800 行、不递增版本号、不保留历史兼容层）

---

## 1. 架构定位与四条硬性红线

Prism 后端服务体系同时支撑 **Lumen 声明式前端的 60fps 帧预算**、**分层沙箱应用隔离**、以及 **三方/AI 微服务零重编动态扩展**：

1. **纯单向异步消息流（绝不阻塞前端 16.6ms 帧预算）**
   - Lumen `.prism` 前端只声明 UI 与 `TypedAction`，不持有套接字、文件句柄或数据库连接。
   - 应用业务模块（`.so`）在 `prism-app-host` Owner Thread 上严禁同步阻塞 IO/RPC；所有后端调用一律通过 `prism::app::MessageBus`（`prism_app_ipc`）异步收发，回包在 Owner Thread 唤醒后经 `Contract::Writer::Batch()` 原子提交最小状态变更。
2. **彻底解耦：零集中式服务门面 SDK**
   - 应用进程内仅提供轻量通信底座 **`prism_app_ipc`**（`MessageBus`、`CallGuard`、`ScopedSubscription`、`ServiceResult<T>`），**不提供**集中式的 `SettingsClient`/`FsClient` 等全局门面类。
   - 各服务独立定义 `.pidl` 协议并生成独立头文件 `prism/protocols/<service>.hpp`；服务寻址通过编译期稳定哈希 `ServiceIdFromName(kServiceName)`（FNV-1a 32-bit）完成，无需在全局枚举占号。
3. **C ABI 封口（[app_module.h](../prism/include/prism/contracts/app_module.h) / [app_service.h](../prism/include/prism/contracts/app_service.h)）**
   - `PrismHostApiV1` 仅保留通用服务总线原语（`invoke_service`、`cancel_service_call`、`subscribe_service`、`unsubscribe_service`、`export_parent_window`），新增任意系统或三方服务均无需修改 C ABI。
4. **声明式单一真源（`.pidl` 一源双出）**
   - 所有服务协议在 `.pidl` 文件中严格声明（核心协议位于 [prism/protocols/idl/](../prism/protocols/idl/)），构建期由 [tools/prism-proto-gen.py](../tools/prism-proto-gen.py) 与 [cmake/PrismProtocolIdl.cmake](../cmake/PrismProtocolIdl.cmake) 自动生成：
     - **`prism/protocols/<stem>.hpp`**：强类型 C++20 `enum class`、DTO 结构体（含 `kServiceName`/`kServiceId`/`kMethodName`/`kMethodId`/`using Reply` 或 `Topic` 契约）与 `nlohmann::json` 编解码，零 `prismd` 服务端依赖。
     - **`prism/protocols/<stem>_descriptor.hpp`**：精确 `MethodDescriptor`（含标准结构化 JSON Schema）、`kServiceDescriptor` 与动态注册辅助函数 `BuildRegisterServiceRequest()`。

---

## 2. 系统拓扑与分层沙箱模型

```mermaid
flowchart LR
    subgraph AppProc["应用沙箱进程 (prism-app-host, NS + Seccomp + Landlock)"]
        Lumen["Lumen UI / Runtime"]
        Mod["App .so (MessageBus + protocols/*.hpp)"]
        Lumen <--> Mod
    end

    subgraph Prismd["微内核服务总线宿主 (prismd)"]
        Epoll["epoll 全双工帧路由"]
        Broker["prism.broker (SO_PEERCRED + Capability + 命名空间隔离)"]
        Core["6 个核心内置服务 (broker/settings/fs/system/apps/fonts)"]
        Proxy["RemoteProxyModule (透明双向代理 + ProxyEnvelope)"]
        Pool["低优先级 Worker 线程池"]
        SQLite[("SQLite WAL")]
        Epoll --> Broker
        Broker --> Core
        Broker --> Proxy
        Core <--> Pool
        Pool <--> SQLite
    end

    subgraph DynamicProviders["独立跨进程动态服务 (ServiceProviderHost)"]
        Portal["prism-portal (prism.file_chooser / prism.dialog / prism.notify)"]
        Launcher["prism-launcher (prism.launcher + 权威 PID 注册)"]
        ThirdParty["第三方/AI 微服务 (app.<app_id>.*)"]
    end

    Mod <-->|"UDS 二进制帧 + SCM_RIGHTS fd"| Epoll
    Proxy <-->|"UDS 全双工 + ProxyEnvelope + PeerDisconnected"| Portal
    Proxy <-->|"UDS 全双工 (apps.launch)"| Launcher
    Proxy <-->|"UDS 全双工"| ThirdParty
```

### 2.1 分层组合应用沙箱与权威身份绑定

- **分层沙箱（`prism/host/process_sandbox.cpp`）**：所有受管应用（含系统桌面外壳与三方应用）启动时均无条件依次应用 **User + Mount + IPC + Net Namespace → `pivot_root` → `NO_NEW_PRIVS` → Landlock LSM → Seccomp-BPF**；应用仅可直接读取自身包内 `assets/`，所有外部配置、文件、宿主机授权、对话框、通知与硬件信息均通过 `prismd` 异步消息完成。
- **权威 PID 绑定**：`prism-launcher` 在 `WorkerBind` 前经 `broker.register_worker` 将 `(pid, proc_start_ticks, app_id, capabilities)` 权威注册给 `prismd`；`prismd` 收到连接时用 `SO_PEERCRED` + `/proc/<pid>/stat` 启动时间戳自动锁定身份，严禁客户端自报或提权。

---

## 3. 全双工二进制帧协议与 `ProxyEnvelope`

所有 UDS 消息使用定长 32 字节小端 `FrameHeader`（[protocol.hpp](../prism/include/prism/svc/protocol.hpp)），单帧负载上限 `4 MiB`（大文件/字体/DMA-BUF 一律经 `SCM_RIGHTS` 传递 `fd`）：

```cpp
enum class MsgType : std::uint8_t {
    Call = 1, Reply = 2, Cancel = 3, Subscribe = 4, Unsubscribe = 5, Event = 6,
};

enum class FrameFlags : std::uint8_t {
    None             = 0u,
    JsonDto          = 1u << 0,
    HasFds           = 1u << 1,
    StreamMore       = 1u << 2,
    ProxyEnvelope    = 1u << 3, // 仅 prismd -> Provider: [u32 meta_len LE][CallerContext JSON][raw payload]
    PeerDisconnected = 1u << 4, // 仅 prismd -> Provider: 通知某调用者进程已断开
};
```

- **零二次解析转发**：`RemoteProxyModule` 将 `CallerContext`（含 `client_id`、`caller_req_id`、`pid`、`uid`、`gid`、`app_id`、`capabilities`、`privileged`）打包为长度前缀元数据并透传原始业务字节与 `SCM_RIGHTS` FD。
- **防伪与隔离**：
  - 普通客户端在 `Call`/`Subscribe` 帧中非法携带 `ProxyEnvelope`/`PeerDisconnected` 会被 `prismd` 直接拒绝（`Status::InvalidArgument`）；
  - `prismd` 校验 `Reply`/`Event` 帧所属 `service_id` 必须归属当前 Provider 连接，杜绝跨服务伪造。

---

## 4. 动态服务注册与命名空间安全策略

通过 `prism.broker` 的 `RegisterService(7)`、`UnregisterService(8)` 与 `topic ServicesChanged(1)` 实现跨进程 UDS 动态服务注册：

| 服务命名空间 | 注册准入条件 | 典型服务 |
| :--- | :--- | :--- |
| **`prism.*`**（系统保留域） | 必须属于可信系统守护进程（`TrustedAuthority` / `TrustedPortal`）且由 `prismd` 权威授予 `service.register_system`（该能力与 `fs.grant.mint` 均在 `ApplyClientContext` / `RegisterWorkerIdentity` 中强行剥离） | `prism.file_chooser`、`prism.dialog`、`prism.notify`、`prism.launcher` |
| **`app.<caller_app_id>.*`**（应用扩展域） | 发起进程已绑定有效 `app_id`、清单声明 `"service.provide"` 能力，且服务名前缀严格匹配自身 `app_id` | 第三方应用后台服务、AI 生成的扩展微服务 |
| **其他顶层名** | 默认拒绝（`Status::PermissionDenied`） | — |

- **生命周期保证**：
  - 禁止覆盖已注册服务（返回 `Status::Busy`）；
  - Caller 发起 `Cancel` 或断开连接时，`RemoteProxyModule` 自动转发 `Cancel` / `Unsubscribe` 及 `PeerDisconnected(CallerContext)`；
  - Provider 主动注销或崩溃断开时，`prismd` 立即移除路由并向所有在途 Caller 回复 `Status::Unavailable`，同时向 `broker.services_changed` 广播下线事件。

---

## 5. 服务目录总览

### 5.1 `prismd` 内置核心服务（6 项）

| 服务名 | `.pidl` 真源 | 核心职责 |
| :--- | :--- | :--- |
| `prism.broker` | [broker.pidl](../prism/protocols/idl/broker.pidl) | 服务发现、JSON Schema 自省、审计日志、权威身份绑定、动态服务注/销与生命周期订阅 |
| `prism.settings` | [settings.pidl](../prism/protocols/idl/settings.pidl) | SQLite WAL 分域键值配置（`app.<app_id>.*` / `system.*`）与前缀变更订阅 |
| `prism.fs` | [fs.pidl](../prism/protocols/idl/fs.pidl) | 应用沙箱目录 IO、原子写入、`SCM_RIGHTS` FD、会话级 `SessionGrantStore` 与受限 `fs.mint_grant`（仅 `TrustedPortal`） |
| `prism.system` | [system.pidl](../prism/protocols/idl/system.pidl) | 主机硬件信息、单调/墙钟时间、温控与树莓派供电遥测 |
| `prism.apps` | [apps.pidl](../prism/protocols/idl/apps.pidl) | 已安装应用清单枚举，并通过总线转发 `prism.launcher` 执行 `apps.launch` |
| `prism.fonts` | [fonts.pidl](../prism/protocols/idl/fonts.pidl) | 系统字体目录（Fontconfig）、多语种 Fallback 解析、用户字体只读 FD 交付与热刷新 |

### 5.2 系统跨进程动态服务（4 项）

| 服务名 | 宿主进程 | `.pidl` 真源 | 核心职责 |
| :--- | :--- | :--- | :--- |
| `prism.file_chooser` | `prism-portal` | [file_chooser.pidl](../prism/protocols/idl/file_chooser.pidl) | 系统级沙箱文件选择模态框（确认后调用 `prism.fs.mint_grant` 返回无宿主机路径泄漏的 `grant_id`） |
| `prism.dialog` | `prism-portal` | [dialog.pidl](../prism/protocols/idl/dialog.pidl) | 统一系统模态确认、警示、危险操作与表单输入对话框 |
| `prism.notify` | `prism-portal` | [notify.pidl](../prism/protocols/idl/notify.pidl) | 窗口锚定底部 Toast 与桌面右上角通知卡片栈（支持动作按钮单播回传与断开自动清理） |
| `prism.launcher` | `prism-launcher` | [launcher.pidl](../prism/protocols/idl/launcher.pidl) | 承接 `prism.apps.launch` 的真实应用拉起与窗口激活队列 |

> **MCP 零重编自动发现**：`prism-mcp` 通过 `prism.broker` 实时获取全部内置与动态服务的完整 JSON Schema；任意新上线的 `prism.*` 或 `app.<id>.*` 服务立即可由 `prism_list_services` 发现并由 `prism_call_service` 直接调用。

---

## 6. `.pidl` 协议编写与动态服务接入速查

1. **定义 `.pidl`**：每个 `service`、`method`、`topic` 必须包含 `///` 摘要、`domain system|app;`、显式数字 ID（≥ 1）、必填 `wire:` 与 `cap:`（无权限显式写 `cap: none;`）。
2. **CMake 生成**：调用 `prism_generate_protocols(TARGET <tgt> IDLS <files...>)`，`tools/prism-proto-gen.py` 在构建期强制校验语法、类型、默认值范围、值嵌套环与全局 FNV-1a 哈希碰撞。
3. **接入 Provider**：独立后台进程包含 [service_provider.hpp](../prism/include/prism/svc/service_provider.hpp) 与 `<stem>_descriptor.hpp`，继承 `svc::IServiceProviderHandler` 并调用 `provider_host.RegisterService(proto::<svc>::BuildRegisterServiceRequest(), &handler)` 即可上线。
4. **详细业务代码示例与完整 DTO 表**：参见 [prism-app-backend Skill](skills/prism-app-backend/SKILL.md) 与 [DTO 速查手册](skills/prism-app-backend/references/dto-and-contract-cookbook.md)。
