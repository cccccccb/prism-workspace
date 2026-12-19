# Prism 内核扩展逐文件改动清单（防漏改、防失步）

> 配套技能：`prism-core-dev`。扩展平台能力时按对应清单逐项打勾，**不得只改一半代码而忘了同步外部配置、SDK 或 Skill 白名单**。

---

## 清单 A：在 `prism-mcp` 新增一个工具（Tool）

按顺序改动以下 6 处，缺一不可：

1. **集中常量与枚举**：
   - [prism/mcp/mcp_types.hpp](../../../../prism/mcp/mcp_types.hpp)：添加 `PRISM_MCP_TOOL_<NAME>` 宏、需要的 `PRISM_MCP_ARG_*` / `PRISM_MCP_VAR_*` 宏，并在 `enum class McpToolType` 新增枚举值。
   - [prism/mcp/mcp_types.cpp](../../../../prism/mcp/mcp_types.cpp)：在 `kToolTypeTable` 注册 `{McpToolType::<Name>, PRISM_MCP_TOOL_<NAME>}`。
2. **强类型返回载荷 DTO**：
   - [prism/mcp/mcp_dto.hpp](../../../../prism/mcp/mcp_dto.hpp)：定义新工具的 `<Name>ResultDto` 并添加 `NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(...)`（禁止在 handler 中手写内联 JSON 对象）。
3. **桥接能力（如需新增底层调用）**：
   - [prism/mcp/mcp_protocol.hpp](../../../../prism/mcp/mcp_protocol.hpp)、[prism/mcp/prism_bridge.cpp](../../../../prism/mcp/prism_bridge.cpp)、应用自省/热重载桥接 [prism/mcp/prism_bridge_inspect.cpp](../../../../prism/mcp/prism_bridge_inspect.cpp) 及单点截屏服务客户端 [prism/mcp/prism_bridge_capture.cpp](../../../../prism/mcp/prism_bridge_capture.cpp)：`prism-mcp` 严禁直接链接 Wayland/图像库，所有截屏经本地 UDS 委托给独立 `prism-captured` 服务（`prism/capture/`）；所有桥接通道均必须使用非阻塞 `poll()` + 全局截止时间与包大小上限。
4. **工具实现与枚举分发**：
   - [prism/mcp/mcp_tools.cpp](../../../../prism/mcp/mcp_tools.cpp) 与 [prism/mcp/mcp_tools_app.cpp](../../../../prism/mcp/mcp_tools_app.cpp)：实现 handler，用 `errors_.Build(McpToolType::..., ...)` / `formatter_.Ok(McpToolType::..., ...)` 构造结果，并在 `ToolHandlers::Dispatch` 的 `kTable` 登记；如果引入子操作 `op`，必须在 `mcp_types.hpp/.cpp` 建独立 `enum class` + 解析表，严禁内联 `== "..."`。
5. **外部数据驱动清单（免重编配置）**：
   - [resources/mcp/catalog.json](../../../../resources/mcp/catalog.json)：在 `tools` 数组新增该工具的 `name`、`description`、`summary_template`、`next_suggested_tools`、`inputSchema`（如新增错误码，同步在 `errors` 添加模板）。
6. **文档与 Skill 同步**：
   - [docs/PRISM_MCP_SPEC.md](../../../PRISM_MCP_SPEC.md)
   - [docs/skills/prism-desktop-operator/references/tools-and-parameters.md](../../prism-desktop-operator/references/tools-and-parameters.md)

---

## 清单 B：在 `prismd`（`prism/svc`）新增一个服务方法

1. **契约与 DTO**：
   - [prism/include/prism/svc/contracts.hpp](../../../../prism/include/prism/svc/contracts.hpp)：在对应 `*Method` 枚举加方法 ID，定义请求/响应 DTO 结构体及 `NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT`；如需新能力权限，在同文件定义 `PRISM_SVC_CAP_*` 宏。
2. **服务端实现与 Broker 描述**：
   - `prism/svc/<service>_service.cpp`：校验请求 DTO、核对调用方 Capability、执行处理并返回强类型响应 DTO；同时更新 `Describe()` 返回的方法 Schema 描述（供 `prism_list_services` 自省）。
3. **应用端 `prism_backend_sdk` 门面**：
   - [prism/include/prism/app/backend_sdk.hpp](../../../../prism/include/prism/app/backend_sdk.hpp) 与对应 `.cpp`：在 `SettingsClient`/`FsClient`/`SystemClient`/`AppsClient` 等门面类添加返回 `CallGuard` 的强类型方法。
4. **文档与 Skill 同步**：
   - [docs/BACKEND_SDK_AND_SERVICE_SPEC.md](../../../BACKEND_SDK_AND_SERVICE_SPEC.md)
   - [docs/skills/prism-app-backend/references/dto-and-contract-cookbook.md](../../prism-app-backend/references/dto-and-contract-cookbook.md)

---

## 清单 C：在 Lumen 新增控件 / 属性 / 内置图标

1. **IR 定义**：
   - `prism/include/prism/ir/`：在 `ControlKind` / `PropId` / 对应枚举补充枚举项（维持 Pre-release 单一契约，不随意升 IR 版本号）。
2. **编译器白名单与编译/降级**：
   - [prism/lumen/catalog.cpp](../../../../prism/lumen/catalog.cpp)：在 `kControls` / `kProps` / `kBuiltinIcons` / `kEnumEntries` 注册精确名称与类型（**严禁**向客户端暴露 `@viewport.*` 或窗口宽高属性）。
   - `prism/lumen/lowerer_nodes.cpp` 与 `prism/lumen/runtime_blueprint.cpp`：接入降级与运行时蓝图绑定；若影响渲染层，同步更新 `prism/render_skia/`。
3. **文档与 Skill 白名单同步**：
   - [docs/LUMEN_LANGUAGE_SPEC.md](../../../LUMEN_LANGUAGE_SPEC.md)
   - [docs/skills/prism-lumen-ui/references/whitelists.md](../../prism-lumen-ui/references/whitelists.md)
   - 如新增字段影响 `emit-cpp`，同步核对 `prism/lumen/cpp_emitter.cpp` 与 [docs/skills/prism-app-backend/references/dto-and-contract-cookbook.md](../../prism-app-backend/references/dto-and-contract-cookbook.md)。
