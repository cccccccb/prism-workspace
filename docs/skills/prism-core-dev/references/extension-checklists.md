# Prism 内核扩展逐文件改动清单（防漏改、防失步）

> 配套技能：`prism-core-dev`。扩展平台能力时按对应清单逐项打勾，**不得只改一半代码而忘了同步外部配置、SDK 或 Skill 白名单**。

---

## 清单 A：新增或扩展一个 MCP 能力 / 后端 Provider（无需修改 `prism-mcp` 本体）

`prism-mcp` 是纯协议网关（仅依赖 `nlohmann_json` 与 `dlopen`，严禁在 `prism/mcp/` 中硬编码业务工具或链接业务库）。扩展 MCP 能力一律在**对应后端模块目录**下以“前端声明 + 后端执行”方式完成：

1. **选择执行模式**：
   - **独立常驻守护进程（推荐 `transport: "uds"`，零 `.so`）**：参考 [prism/capture/](../../../../prism/capture/)，在守护进程 UDS 服务端响应 `mcp_invoke`（及可选 `mcp_overview`），输入/输出使用 [provider_dto.hpp](../../../../prism/include/prism/mcp/provider_dto.hpp) 的 `ProviderInvokeRequestDto` / `ProviderInvokeReplyDto`；若需随会话自动拉起，同步在 [resources/sessions/services.d/](../../../../resources/sessions/services.d/) 新增 `<NN>-<id>.json`。
   - **本地执行插件（`transport: "plugin"`，`.so`）**：参考 [prism/svc/mcp_provider.cpp](../../../../prism/svc/mcp_provider.cpp) / [prism/lumen/mcp_provider.cpp](../../../../prism/lumen/mcp_provider.cpp)，实现 [provider_abi.h](../../../../prism/include/prism/mcp/provider_abi.h) 的稳定 C ABI `prism_mcp_provider_entry()`（隐藏内部符号，所有 JSON 响应通过 `WriteJsonToBuffer` / `FreeStringBuffer` 传递）。
2. **编写前端声明插件（免编译热更新）**：
   - 在 `<backend>/mcp/manifest.json` 声明 `id`、`transport`、`tools`（`name` / `description` / `summary_template` / `next_suggested_tools` / `inputSchema`）、以及可选的 `resources`（静态 `file` 或动态 `tool` 绑定）、`prompts`、`errors` 错误模板与 `supports_overview`。
   - 如附带指南或 Prompt，放在同目录 `<backend>/mcp/guides/*.md` 与 `<backend>/mcp/prompts/*.md`。
3. **注册 CMake 构建与安装规则**：
   - 在 `<backend>/CMakeLists.txt` 调用 `prism_add_mcp_provider(ID <domain> MANIFEST_DIR "${CMAKE_CURRENT_LIST_DIR}/mcp" ...)`（参见 [PrismMcpProvider.cmake](../../../../cmake/PrismMcpProvider.cmake)），自动同步到构建目录和安装目录的 `share/prism/mcp/providers/<domain>/`。
4. **文档与 Skill 同步**：
   - [docs/PRISM_MCP_SPEC.md](../../../PRISM_MCP_SPEC.md)
   - [docs/skills/prism-desktop-operator/references/tools-and-parameters.md](../../prism-desktop-operator/references/tools-and-parameters.md)

---

## 清单 B：在 `prismd`（`prism/svc`）新增一个服务或方法

1. **独立协议头与强类型消息契约**（`ServiceId` 由 `ServiceIdFromName(kServiceName)` 编译期稳定哈希自动生成）：
   - 在 [prism/include/prism/protocols/](../../../../prism/include/prism/protocols/) 下修改对应 `<service>.hpp`（新增服务则新建独立 `<service>.hpp`，严禁堆积到单个总文件）：定义 `kServiceName`、`kServiceId = svc::ServiceIdFromName(kServiceName)`、`Method`/`Topic` 枚举、请求/回执/事件结构体（每个请求结构体含 `kServiceName`/`kServiceId`/`kMethodName`/`kMethodId`/`using Reply`，每个订阅结构体含 `kServiceName`/`kServiceId`/`kTopicName`/`kTopicId`/`using Event`）及 `NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT`。
   - 如需新能力权限，在 [prism/include/prism/protocols/common.hpp](../../../../prism/include/prism/protocols/common.hpp) 定义 `PRISM_SVC_CAP_*` 宏。
2. **服务端实现与 Broker 描述**：
   - `prism/svc/<service>_service.cpp`：校验请求 DTO、核对调用方 Capability、执行处理并返回强类型回执；同时更新 `Describe()` 返回的方法 Schema 描述（供 `prism_list_services` 自省）。`BrokerPolicyEngine::RegisterService()` 会自动校验不同服务名是否存在哈希碰撞。
3. **应用侧零新增封装（无需改 `prism_app_ipc`）**：
   - 任何满足 `ServiceRequestMessage` / `ServiceSubscriptionMessage` 约束的协议结构体均可直接通过应用侧 `prism::app::MessageBus::Send` / `Subscribe` 收发，无需为单个服务额外编写门面类。
4. **文档与 Skill 同步**：
   - [docs/BACKEND_SDK_AND_SERVICE_SPEC.md](../../../BACKEND_SDK_AND_SERVICE_SPEC.md)
   - [docs/skills/prism-app-backend/references/dto-and-contract-cookbook.md](../../prism-app-backend/references/dto-and-contract-cookbook.md)

---

## 清单 C：在 Lumen 新增控件 / 属性 / 内置纯函数

1. **C++20 `consteval` 单一真源（`prism/include/prism/ui/`）**：
   - [ui_enums.hpp](../../../../prism/include/prism/ui/ui_enums.hpp)：新增 `ControlKind` / `PropId` / 强类型枚举及 `kEnumEntries` 映射（维持 Pre-release 单一契约，不随意升 IR 版本号）。
   - [ui_prop_schema.hpp](../../../../prism/include/prism/ui/ui_prop_schema.hpp)：在 `kPropMetas` 注册 DSL 名称、别名、值类型、边界、脏标记、影响位、状态覆写与插值资格（**严禁**向客户端暴露 `@viewport.*` 或窗口宽高属性）。
   - [ui_control_schema.hpp](../../../../prism/include/prism/ui/ui_control_schema.hpp)：在 `kControlMetas` 注册控件元数据、布局角色、缓存策略与允许属性掩码。
2. **Runtime 绑定与纯图元行为注册（不改动渲染器控件分支）**：
   - [prism/runtime/property_bindings.cpp](../../../../prism/runtime/property_bindings.cpp)：在 `PropertyBinder::Impl::Bindings()` 为 `SceneBound` 属性绑定目标成员指针（`consteval Validate()` 会在编译期强制交叉校验类型与下标）。
   - [prism/runtime/control_registry.cpp](../../../../prism/runtime/control_registry.cpp)：注册新控件的 `measure` / `layout_children` / `emit_visuals`；`emit_visuals` 只能发射 `RenderTree` 现有基础图元（`RectVisual`、`RoundedRectVisual`、`TextVisual`、`ImageVisual`、`IconVisual`、`ExternalSurfaceVisual` 等），禁止向渲染树添加具体业务控件图元。
   - 若新增事件槽，在 [event_binding.hpp](../../../../prism/include/prism/runtime/event_binding.hpp) 与 [runtime_blueprint.cpp](../../../../prism/lumen/runtime_blueprint.cpp) 注册结构化 `EventSlot`，禁止使用字符串前缀拼接编码事件。
3. **新增表达式内置纯函数**：
   - 在 [compiled_package_ir.hpp](../../../../prism/include/prism/ir/compiled_package_ir.hpp) 的 `BuiltinFn`、[prism/lumen/builtin_expr_p.hpp](../../../../prism/lumen/builtin_expr_p.hpp) 的 `kBuiltinExprSpecs` 与 [prism/lumen/runtime_expr_vm.cpp](../../../../prism/lumen/runtime_expr_vm.cpp) 的 `kBuiltinEvaluators` 同步新增条目。
4. **文档与 Skill 白名单同步**：
   - [docs/LUMEN_LANGUAGE_SPEC.md](../../../LUMEN_LANGUAGE_SPEC.md)
   - [docs/skills/prism-lumen-ui/references/whitelists.md](../../prism-lumen-ui/references/whitelists.md)
   - 如新增字段影响 `emit-cpp`，同步核对 `prism/lumen/cpp_emitter.cpp` 与 [docs/skills/prism-app-backend/references/dto-and-contract-cookbook.md](../../prism-app-backend/references/dto-and-contract-cookbook.md)。
