# Prism 后端服务框架与 SDK 架构规范（`prism_svc` / `prismd` / `prism_backend_sdk`）

> **状态**：设计定稿（Stage 2.3.5 实施基线，涵盖 Stage 2.5 网络与音视频专项契约及 Stage 3 AIOS 接口预留）  
> **前置基线**：Stage 1（异步帧构建）、Stage 2.2（Lumen 编译器与 `.pir` IR，`435fb16`）、Stage 2.3（Lumen 渲染反馈运行时与 `PRISM_REGISTER_MODULE`，`50af4a8`）  
> **适用约束**：遵守 [CODING_STYLE.md](CODING_STYLE.md) 与 [RELEASE_POLICY.md](RELEASE_POLICY.md)（C++20、无 Qt、无 `goto`、生产单文件 ≤ 800 行、单一开发契约不递增版本号）

---

## 1. 架构定位与设计红线

Prism 的后端体系必须同时满足三个目标：**不破坏 Lumen 纯声明式前端与 60fps 帧预算**、**支撑真实桌面应用迁移（含网络与音视频）**、**为 Stage 3 AIOS 提供统一、可鉴权、低延迟的 OS 能力底座**。

为此确立四条不可妥协的架构红线：

1. **纯单向异步数据流（绝不阻塞前端 16.6ms 帧预算）**
   - Lumen `.prism` 前端只声明 UI 与 `TypedAction`，绝不直接持有套接字、文件句柄、数据库连接或媒体解码器。
   - App 业务模块（`.so`）在 `prism-app-host` Owner Thread 上严禁发起同步阻塞 IO/RPC；所有后端调用一律异步派发，回包在 Owner Thread 唤醒后统一走 `BeginStateBatch() -> SetSlot...() -> CommitStateBatch()`，仅重算最小 `DirtyChunk`。
2. **进程内开发 SDK 与进程外系统服务解耦**
   - **`prism_backend_sdk`（App 进程内）**：负责强类型状态批提交、服务调用代理、生命周期自动取消与错误恢复。
   - **`prismd`（OS 进程外服务宿主）**：托管跨应用共享状态、硬件/网络/存储代理与权限裁决；禁止应用 `.so` 直接绕过权限操作全局文件系统、音频设备或各自链接重型 TLS/解码库。
3. **C ABI 封口（停止按业务堆叠 `PrismHostApiV1` 函数指针）**
   - 在 [app_module.h](../prism/include/prism/contracts/app_module.h) 尾部仅追加一组通用服务总线原语，后续新增任何 OS 服务均通过 `service_id / method_id` 扩展，不再修改 C ABI。
4. **一源双出（Single Schema, Dual Export）**
   - 所有系统服务接口采用统一结构化 `ServiceContractSchema`（方法、强类型 DTO、权限 `capability`、风险等级 `RiskLevel`、流式模式）定义：
     - **出口 1**：映射为 C++20 强类型客户端 SDK（供 App `.so` 与 `prism-app-host` 调用，走二进制本地帧）。
     - **出口 2**：Stage 3 自动导出为标准 MCP Tools + Skill 描述（供 System AI / App Sub-Agent 与外部 AI 调用），复用同一条 `prism.broker` 鉴权链，杜绝双套接口漂移。

---

## 2. 后端服务框架选型与整体拓扑（`prism_svc` + `prismd`）

### 2.1 技术选型结论（针对 Raspberry Pi 4B ARM64 优化）

不引入 gRPC/Protobuf、D-Bus/GLib 或分散式本地 HTTP 微服务群（规避 ARM64 体积膨胀、冷启动劣化、主循环污染与多进程内存开销），采用零重型外部依赖的轻量微内核架构：

| 层次 | 选型方案 | 核心收益 |
| --- | --- | --- |
| **控制面 / RPC 传输** | Unix Domain Socket（`AF_UNIX`，`SOCK_STREAM`） | 内核级 `SO_PEERCRED` 获取对端真实 PID/UID（防伪造）；原生 `SCM_RIGHTS` 传递受控 `fd` / `memfd`（零拷贝）。 |
| **高频流通道** | 复用 [channel.hpp](../prism/include/prism/ipc/channel.hpp) POSIX SHM RingBuffer + `eventfd` | 用于音频进度/频谱、系统高频遥测、未来 AI 流式 Token 推送，避免高频小包 syscall 风暴。 |
| **线协议编码** | 32B 固定二进制帧头 + 双载荷模式 | 热路径使用定长二进制结构（零堆分配）；控制/扩展/MCP 路径使用强类型 DTO JSON（复用 `nlohmann_json`，禁止手拼 JSON）。 |
| **宿主拓扑** | 单聚合常驻宿主 `prismd` + 按需加载插件 `.so` | 独立于 `prism-wm` / `prism-launcher`（业务服务崩溃绝不拖死合成器）；同时避免十几个守护进程耗尽 Pi 4B 内存（目标常驻 `< 8 MB`）。高危/重计算服务（如音视频解码）以独立 Worker 进程挂载到总线。 |
| **并发与调度** | 单线程 `epoll` 主循环 + 有界低优先级 Worker 线程池（2~4 线程） | 路由与鉴权无锁微秒级完成；阻塞 IO（磁盘/SQLite/网络）下沉至 `nice` 降权 Worker 线程，不与 `prism-wm` / Skia GLES 抢占 60fps CPU。 |
| **持久化存储** | 系统自带 `libsqlite3`（WAL 模式） | 原子事务、防断电损坏、支持索引查询；统一支撑 `prism.settings`、应用状态与 Stage 3 `prism.memory`。 |

### 2.2 系统拓扑

```mermaid
flowchart LR
    subgraph AppProc["应用进程 (prism-app-host)"]
        Lumen["Lumen UI / Session"]
        Mod["App .so / Zero-C++ Bridge"]
        SDK["prism_backend_sdk (StateBatchGuard / ServiceClient)"]
        Lumen <--> Mod
        Mod <--> SDK
    end

    subgraph Prismd["系统能力宿主 (prismd)"]
        Epoll["epoll 路由与帧编解码"]
        Broker["prism.broker (SO_PEERCRED + Capability 白名单)"]
        Pool["低优先级 Worker 线程池 (2-4 线程)"]
        SQLite[("SQLite WAL (system.db / app.db)")]
        Plugins["按需插件 .so (settings / fs / system / net / audio / media控制面)"]
        Epoll --> Broker --> Plugins
        Plugins <--> Pool
        Pool <--> SQLite
    end

    subgraph Isolated["独立隔离域"]
        Launcher["prism-launcher (prism.apps)"]
        MediaWorker["prism-media-worker (FFmpeg + V4L2 M2M 硬解)"]
        WM["prism-wm (wlroots-0.18 + linux-dmabuf)"]
    end

    SDK <-->|"UDS 二进制帧 + SCM_RIGHTS fd / SHM"| Epoll
    Plugins <-->|"控制面"| Launcher
    Plugins <-->|"会话控制"| MediaWorker
    MediaWorker -->|"wl_subsurface + DMA-BUF 零拷贝"| WM
    Lumen -->|"Wayland EGL / Skia"| WM
```

### 2.3 二进制帧协议（`prism_svc` Wire Format）

所有 UDS 消息采用定长 32 字节小端帧头，后接 `payload_len` 字节负载（单帧上限 `4 MiB`，超大载荷必须改用 `SCM_RIGHTS` 传递 `memfd`）：

```cpp
struct PrismSvcFrameHeader {
    uint32_t magic;       // 0x50535643 ("PSVC")
    uint16_t version;     // 1 (遵循 RELEASE_POLICY，保持单一当前值)
    uint8_t  msg_type;    // 1=Call, 2=Reply, 3=Cancel, 4=Subscribe, 5=Unsubscribe, 6=Event
    uint8_t  flags;       // bit0: BinaryPayload(0)/JsonDtoPayload(1), bit1: HasFds, bit2: StreamMore
    uint64_t req_id;      // 客户端单调递增关联 ID（Event 时为 sub_id）
    uint32_t service_id;  // 稳定服务 ID（由枚举/哈希表注册）
    uint32_t method_id;   // 方法或事件主题 ID
    uint32_t status_code; // Reply/Event 状态码（0=Ok，其余为 typed PrismSvcStatus）
    uint32_t payload_len; // 紧随帧头的负载字节数
};
static_assert(sizeof(PrismSvcFrameHeader) == 32);
```

核心协议不变量：
- **状态码类型化**：`Ok`、`InvalidArgument`、`PermissionDenied`、`RequiresConfirmation`、`NotFound`、`Busy`、`Timeout`、`Cancelled`、`Unavailable`、`InternalError`。
- **帧头不携带信任身份**：调用方 `app_id` 与能力集由 `prismd` 结合 `SO_PEERCRED`（PID/UID）和 `prism-launcher` 注册表权威判定，绝不信任客户端自报身份。

---

## 3. C ABI 封口与 C++20 后端 SDK（`prism_backend_sdk`）

### 3.1 C ABI 通用总线尾部（[app_module.h](../prism/include/prism/contracts/app_module.h)）

保持 `PRISM_APP_ABI_V1 = 1`，仅在 `PrismHostApiV1` 与 `PrismAppModuleV1` 末尾追加通用服务总线原语，彻底封口 ABI 膨胀：

```c
typedef struct PrismServiceCallV1 {
    uint32_t struct_size;
    uint32_t service_id;
    uint32_t method_id;
    uint32_t flags;
    PrismBytesViewV1 payload;
    int32_t attached_fd; /* -1 表示无附带 fd；Host 在返回前 dup 接管 */
} PrismServiceCallV1;

typedef struct PrismServiceReplyV1 {
    uint32_t struct_size;
    uint64_t request_id;
    uint32_t status_code;
    uint32_t flags;
    PrismBytesViewV1 payload;
    int32_t attached_fd; /* 仅回调期间借用；保留需 dup */
    PrismStringViewV1 diagnostic;
} PrismServiceReplyV1;

typedef struct PrismServiceEventV1 {
    uint32_t struct_size;
    uint64_t subscription_id;
    uint32_t service_id;
    uint32_t topic_id;
    uint32_t flags;
    PrismBytesViewV1 payload;
    int32_t attached_fd;
} PrismServiceEventV1;
```

- **`PrismHostApiV1` 可选尾部新增**：
  - `uint64_t (*invoke_service)(void *ctx, const PrismServiceCallV1 *call);`
  - `int32_t (*cancel_service_call)(void *ctx, uint64_t request_id);`
  - `uint64_t (*subscribe_service)(void *ctx, uint32_t service_id, uint32_t topic_id, PrismBytesViewV1 filter);`
  - `int32_t (*unsubscribe_service)(void *ctx, uint64_t subscription_id);`
- **`PrismAppModuleV1` 可选尾部新增**：
  - `void (*on_service_reply)(void *instance, const PrismServiceReplyV1 *reply);`
  - `void (*on_service_event)(void *instance, const PrismServiceEventV1 *event);`

> 线程与生命周期契约：所有调用与回调严格运行在 Host Owner Thread；`invoke_service` 立即返回 `request_id`（0 表示拒绝），回调绝不会在 `invoke_service` 返回前同步重入；模块 `destroy()` 前，Host 自动取消并清理该实例在 `prismd` 上的全部在途调用与订阅。

### 3.2 C++20 后端 SDK 核心组件

1. **`StateBatchGuard`（RAII 原子批提交）**
   - 构造时调用 `host->begin_state_batch`，析构时自动调用 `host->commit_state_batch`，搭配 `prismc emit-cpp` 生成的强类型状态代理，杜绝遗漏提交与碎帧重算。
2. **`ServiceClient`（请求关联与表驱动回包分派）**
   - 维护 `req_id -> PendingCall` 与 `sub_id -> TopicHandler` 注册表；提供强类型 DTO 自动编解码与超时/取消管理。
   - `ModuleAdapter`（[module_adapter.hpp](../prism/include/prism/app/module_adapter.hpp)）自动对接 `on_service_reply` / `on_service_event`。
3. **`CallGuard` / `ScopedSubscription`（RAII 生命周期绑定）**
   - 作为业务模块成员变量持有，对象析构时自动调用 `cancel_service_call` / `unsubscribe_service`，根治悬空指针与晚到回调。
4. **领域强类型 Facade**
   - `SettingsClient`、`FsClient`、`SystemClient`、`AppsClient`、`NetClient`、`AudioClient`、`MediaClient`，业务模块零裸字节、零字符串协议拼接。
5. **Zero-C++ / AI 生成应用共享通路**
   - 无 C++ `.so` 的纯 Lumen 应用或 AI 实时生成应用，由 `prism-app-host` 内置的 `DefaultServiceBridge` 直接通过同一 `ServiceClient` 与 `prismd` 通信，受同一套 `prism.broker` 策略约束。

---

## 4. 统一服务契约（Service Schema）与安全闸门（`prism.broker`）

每个注册到 `prismd` 的服务插件必须导出静态描述符表（`ServiceDescriptor`）：

```cpp
enum class RiskLevel : uint8_t { Low = 0, Medium = 1, High = 2 };
enum class CallMode : uint8_t { Unary = 0, ServerStream = 1, EventTopic = 2 };

struct MethodDescriptor {
    uint32_t method_id;
    std::string_view name;           // 如 "settings.get" / "fs.write_text"
    std::string_view capability;     // 所需 manifest capability，如 "settings.read" / "fs.write"
    RiskLevel risk;                  // Low=白名单直通, Medium=审计/限流, High=强制用户确认或特权
    CallMode mode;
    std::string_view input_schema;   // 精简 JSON Schema（供 Stage 3 MCP Tool 直接导出）
    std::string_view output_schema;
    std::string_view summary;        // 短描述（供 AI Skill 检索）
};
```

**鉴权流程（`< 0.1 ms` 确定性 C++ 裁决）**：
1. UDS 建连时 `prismd` 通过 `getsockopt(SOL_SOCKET, SO_PEERCRED)` 锁定对端 `pid / uid`。
2. 结合 `prism-launcher` 签发的实例上下文加载该应用的 `app_id` 与 `manifest.json` 声明的 `capabilities` 白名单（无声明即默认拒绝）。
3. 每次 `Call` / `Subscribe` 在 `epoll` 线程查表校验：
   - 缺失 `capability` → 立即返回 `PermissionDenied`。
   - `RiskLevel::High` 且调用方无特权 → 返回 `RequiresConfirmation` 或路由至用户确认链路（与未来 System AI 安全闸门完全统一）。
   - 全程写入轻量环形审计日志（`timestamp / app_id / service / method / decision`）。

---

## 5. 基础后端模块全集（4 大类 · 12 模块）

### 5.1 核心治理与运行底座（Foundation）

| 模块 | 阶段 | 核心能力与存储 |
| --- | --- | --- |
| **`prism.broker`** | **Phase A (2.3.5)** | 服务注册表、`SO_PEERCRED` + `manifest.json` 权限白名单、风险等级裁决、调用审计、Schema 自省（`broker.list_services` / `broker.describe`）。 |
| **`prism.settings`** | **Phase A (2.3.5)** | 分域 KV 配置存储（`system.*` 只读/特权写，`app.<id>.*` 应用私有读写），基于 **SQLite WAL** 事务持久化；支持 `get / set / remove / list_prefix` 及按前缀订阅实时变更。 |
| **`prism.apps`** | **Phase A (2.3.5)** | 薄封装复用现有 `prism-launcher` 控制面：应用清单查询、启动/激活、运行实例订阅与焦点状态广播，不重复造轮子。 |

### 5.2 数据与内容存储（Data & Storage）

| 模块 | 阶段 | 核心能力与性能设计 |
| --- | --- | --- |
| **`prism.fs`** | **Phase A (2.3.5)** | 沙箱化异步文件服务：1）默认仅放行应用私有数据目录与 `assets` 只读目录；2）用户经 Host 文件选择器（`app_task`）选中的外部路径由 Host 授予会话级路径令牌后放行。支持 `read_bytes / write_atomic / stat / list_dir / watch(inotify) / open_fd(SCM_RIGHTS)`，全异步 Worker 池执行。 |
| **`prism.clipboard`** | **Phase B (2.5)** | 系统剪贴板读写与变更订阅，支持文本与图片/二进制大载荷（`memfd` 零拷贝），对接 Wayland 数据控制协议。 |
| **`prism.assets`** | **Phase B (2.5)** | 异步图标查找、图片解码缩放与磁盘缩略图缓存（SQLite 索引 + 文件缓存），通过 `memfd` 交付像素，消除多进程重复解码。 |

### 5.3 桌面交互、网络与音视频引擎（Desktop, Network & Media）

| 模块 | 阶段 | 架构与性能关键设计 |
| --- | --- | --- |
| **`prism.system`** | **Phase A 轻量 (2.3.5) / Phase B 完整 (2.5)** | Phase A：系统时钟、基础硬件信息、**Pi 4B 温度与供电告警（`vcgencmd` / sysfs `throttled` 状态）**周期遥测；Phase B：屏幕亮度、电源控制（关机/重启/休眠，`RiskLevel::High`）、蓝牙与外设状态。 |
| **`prism.notify`** | **Phase B (2.5)** | 统一系统通知队列、进度更新、交互按钮回调、免打扰开关，与 `prism-topbar` 联动。 |
| **`prism.net`** | **契约冻结 (2.3.5) / 实施 (2.5)** | 1. 基于 **`libcurl`（`curl_multi` 挂载进 `prismd` `epoll` 主循环）+ `openssl 3.5.7`**，全局复用 HTTP/2 连接池与 DNS 缓存；<br>2. 提供 **HTTP Request/Response**、**SSE / Chunked 流式通道**（直接支撑 Stage 3 远端 Qwen 模型流式输出）、**WebSocket 全双工** 与 **Linux `netlink` 网络状态订阅**；<br>3. 强制走 `prism.broker` 域名白名单与私网 SSRF 拦截；大响应体直写 `memfd` 或 `prism.fs` 授权路径。 |
| **`prism.audio`** | **契约冻结 (2.3.5) / 实施 (2.5)** | 优先对接 **PipeWire**（多路混音、HDMI/3.5mm/蓝牙热切换、低延迟），无 PipeWire 环境自动降级 **ALSA（`libasound.so.2`）**。提供主音量/静音/设备路由、应用音频流播放、以及**麦克风 PCM 采集**（为 Stage 3 语音交互预留）。 |
| **`prism.media` + `prism-media-worker` + `VideoSurface`** | **契约冻结 (2.3.5) / 实施 (2.5)** | **严格遵守三条性能与隔离红线**：<br>1. **进程隔离**：`prismd` 仅保留轻量控制面与会话调度；FFmpeg 7（`libavformat/libavcodec/libswscale/libswresample`）+ Pi 4B V4L2 M2M 硬解流水线运行在按需拉起的独立 **`prism-media-worker`** 进程，解码崩溃绝不拖死 `prismd` 或桌面。<br>2. **零拷贝视频显示（绕过 Skia 重绘）**：Lumen 前端声明 `VideoSurface(stream: state.stream_id, fit: .contain)` 占位控件，不接触帧像素；主路径由 `prism-media-worker` 将硬件解码输出的 **DMA-BUF fd** 通过 Wayland **`wl_subsurface` + `zwp_linux_dmabuf_v1`** 直通 `prism-wm`（`wlroots-0.18`）合成——播放期间 `Scene` / `RenderTree` / Skia **零重绘**；软解或复杂圆角/模糊叠加时降级为 `memfd` 环形缓冲 + `EGLImage` 纹理直更。<br>3. **音频主时钟 + 低频状态节流**：Worker 内以音频时钟做 A/V 同步，向 UI 回报进度/缓冲节流至 **4~10 Hz**。支持播放控制、元数据/缩略图提取、低优先级异步转码与摄像头/录屏采集。 |

### 5.4 AIOS 语义与记忆扩展（Phase C — Stage 3 落地）

| 模块 | 阶段 | 核心职责 |
| --- | --- | --- |
| **`prism.semantic`** | **Phase C (Stage 3)** | 汇聚运行中各 `prism-app-host` 的 `LumenSession::CaptureSemanticSnapshot()`，提供全桌面低 Token 屏幕语义查询与语义动作派发。 |
| **`prism.mcp` & `prism.memory`** | **Phase C (Stage 3)** | 自动读取 `prism.broker` 的 `ServiceDescriptor` 导出标准 MCP Tools 与 Skill 描述；基于同一 **SQLite WAL** 底座提供用户长期偏好与任务上下文记忆。 |

---

## 6. ARM64 Sysroot 依赖现状与分阶段施工路线

### 6.1 实测 ARM64 Sysroot 现状（`/home/ss/opt/prism-arm64-sysroot`）

| 依赖 | 运行时 `.so` | 开发头文件 / `.pc` | 所需阶段与动作 |
| --- | --- | --- | --- |
| `openssl` (3.5.7) | 已就绪 | 已就绪 | Stage 2.5 直接使用 |
| `linux-dmabuf-v1` | 已就绪（wlroots-0.18） | 已就绪 | Stage 2.5 直接使用 |
| `libsqlite3` | 已存在 (`libsqlite3.so.0`) | 需同步 `libsqlite3-dev` | **Stage 2.3.5** 同步头文件后启用 |
| `libcurl` | 已存在 (`libcurl.so.4.8.0`) | 需同步 `libcurl4-openssl-dev` | **Stage 2.5** 同步头文件后启用 |
| FFmpeg 7 (`libavcodec` 等) | 已存在 (`libavcodec.so.61`) | 需同步 `libav*-dev` / `libsw*-dev` | **Stage 2.5** 同步头文件后启用 |
| ALSA / PipeWire | 已存在 (`libasound.so.2`) | 需同步 `libasound2-dev` / `libpipewire-0.3-dev` | **Stage 2.5** 同步头文件后启用 |

### 6.2 分阶段实施路线与验收门禁

1. **Stage 2.3（已完成并提交，`50af4a8`）**
   - `prism_lumen_runtime`、CPU O(1) 子树跳过、Skia GPU 不透明层缓存、`PRISM_REGISTER_MODULE`。
2. **Stage 2.3.5（下一步：后端总线与 SDK 底座）**
   - 补齐 `libsqlite3-dev` 头文件；
   - 实现 `prism_svc`（UDS 帧协议、`SO_PEERCRED`、`SCM_RIGHTS`、`epoll` + 低优先级 Worker 池）与 `prismd` 宿主；
   - 扩展 C ABI 通用服务总线尾部 + 实现 `prism_backend_sdk`（`StateBatchGuard`、`ServiceClient`、`ScopedSubscription`、Phase A Facades）；
   - 落地 **Phase A 四大模块**：`prism.broker`、`prism.settings`（SQLite WAL）、`prism.fs`、`prism.system`（轻量版）及 `prism.apps` 薄封装；
   - 同步落盘 `prism.net` / `prism.audio` / `prism.media` 协议契约头文件与 `VideoSurface` 占位定义；
   - 验收：代码规范门禁、Host 端到端 UDS + SQLite + Broker 权限拦截冒烟测试、ARM64 全量交叉编译零警告。
3. **Stage 2.4（全量应用 Lumen 化 + 旧 DSL 退场 + Pi 4B 实机压测）**
   - 基于 Lumen + `prism_backend_sdk` + `prismd` 迁移 `prism-notepad`、`demo_settings`、`demo_player`（先接入新契约与基础控制面）、Shell 组件及共享面板；
   - 删除旧 v1 DSL 源码（保留 git 历史）；
   - 打包 `.deb` 部署至 Pi 4B 真机，对比 Stage 1 基线验收帧构建耗时、CPU 占用与 GPU 缓存命中率。
4. **Stage 2.5（网络与音视频引擎专项）**
   - 同步 `libcurl` / FFmpeg / PipeWire-ALSA `-dev` 头文件；
   - 落地 `prism.net`（HTTP/2 + SSE 流式 + WebSocket + `netlink`）、`prism.audio`（播放/混音/录音）、`prism.media` + `prism-media-worker` + `VideoSurface`（V4L2 硬解 + `wl_subsurface` / `linux-dmabuf` 零拷贝直通 `prism-wm`）；
   - 升级 `demo_player` 为真实硬解零拷贝播放器并在 Pi 4B 物理屏验证 1080p 播放下的 UI 60fps 独立性。
5. **Stage 3（AIOS 操作系统层）**
   - 复用 `prism.net`（SSE 远端 Qwen 模型网关）、`prism.audio`（语音采集）、`prism.broker`（确定性安全闸门）与 SQLite 底座，落地 `prism.semantic`、`prism.mcp`、`prism.memory`、System AI 与轻量 App Sub-Agent。
