# Prism MCP 手把手操作配方与 12 类错误恢复手册

> 配套技能：`prism-desktop-operator`。精确参数白名单见 [tools-and-parameters.md](tools-and-parameters.md)。

---

## 1. 6 套端到端手把手配方（照着每一步做，不要跳步）

### 配方 1：会话健康体检
1. 调用 `prism_get_overview()`。
   - 核对 `result.wm.connected == true`（`outputs` 非空）、`result.daemon.connected == true`（`service_count >= 5`）、`result.theme.connected == true`。
2. 调用 `prism_system_info()`。
   - 记录 `info.cpu_cores`、`info.memory_available_kb`、`info.uptime_sec`、`telemetry.under_voltage_now`。
3. 汇报精确数值；只要任一子系统 `connected == false` 或 `under_voltage_now == true`，必须在结论首行标红告警，禁止报“一切正常”。

### 配方 2：启动两个应用并横向平铺
1. 调用 `prism_get_overview()`，确认 `installed_apps` 中存在 `"prism_notepad"` 和 `"demo_settings"`。
2. 调用 `prism_launch_app(app_id="prism_notepad")`，确认 `ok == true && verified == true`（记录 `instance_id`、`pid`、`milestone`）。
3. 调用 `prism_launch_app(app_id="demo_settings")`，确认 `ok == true && verified == true`。
4. 调用 `prism_window_control(op="layout", value="splith")`，确认 `ok == true`。
5. 调用 `prism_get_window_tree()`，确认两个视图都在树里且具有有效宽/高矩形。

### 配方 3：安全切换主题与明暗配色
1. 先查现状：`prism_window_control(op="get_theme")`，记录当前 `id`、`color_scheme`、`generation`。
2. 切换主题：`prism_window_control(op="set_theme", value="translucent")`（仅限 `glass` / `square` / `translucent` / `transparent`）。
3. 切换明暗：`prism_window_control(op="set_color_scheme", value="light")`（仅限 `dark` / `light`）。
4. 核对 `ok == true`、`result.status` 为 `"applied"` 或 `"current"`、且 `generation >= 原值`。

### 配方 4：沙箱配置与文件持久化（写后必回读）
1. 先从 `prism_get_overview()` 读取 `result.daemon.agent_app_id`（例如 `"prism.mcp.agent"`）。
2. 写配置：`prism_settings_set(key="app.prism.mcp.agent.note", value_json="\"ok-v1\"")`（注意字符串值必须双层引号！）。
   - 核对 `ok == true && verified == true && result.readback.found == true`。
3. 写文件：`prism_fs_write(path="notes/hello.txt", content="hello prism")`，确认 `ok == true` 且 `bytes_written == 11`。
4. 回读：`prism_fs_read(path="notes/hello.txt")`，核对 `result.content == "hello prism"`；再调 `prism_fs_list(path="notes")` 确认文件存在。

### 配方 5：校验并迭代修复一段 Lumen UI
1. 不确定语法先调 `prism_read_guide(topic="lumen-dsl")`（或切到 `$prism-lumen-ui` 查白名单）。
2. 调 `prism_lumen_validate(source="...")` 或 `prism_lumen_validate(file_path="/abs/path/app.prism")`。
3. 若返回 `ok == false`（`code == "compile_error"`），按 `error.fix_hint` 的精确 `line`/`column` 修改源码并重新校验，**直到 `ok == true`**。

### 配方 6：动态发现并直调任意 `prismd` 服务
1. 调 `prism_list_services(include_methods=true)`。
2. 从返回列表里复制精确的数字 `service_id`、数字 `method_id` 和请求 DTO 字段名。
3. 调 `prism_call_service(service_id=..., method_id=..., payload={...})` 并核对返回。

---

## 2. 全 12 类错误码精确恢复决策表

| `error.code` | 真实含义 | 立刻执行的恢复动作 |
| :--- | :--- | :--- |
| `invalid_argument` | 漏填必填参数、`op` 不在 9 个白名单内、`value` 为空或 `value_json` 不是合法 JSON | 查 [tools-and-parameters.md](tools-and-parameters.md) 修正参数后重试（最多 2 次） |
| `not_found` | 沙箱文件不存在、指南主题名错误或配置键未找到 | 先用 `prism_fs_list(path=".")` 核实目录内容；指南仅支持 `quickstart`/`lumen-dsl`/`recipes` |
| `permission_denied` | 尝试写 `system.*` 或越权访问非当前沙箱资源 | 改写 `app.<agent_app_id>.*`；若业务确需写 `system.*`，**停止重试**并请用户以 `--allow-system-write` 重启 `prism-mcp` |
| `unavailable` | 连不上 `prismd` 套接字 | 停止写操作，调 `prism_get_overview()` 记录 `daemon.error`，汇报用户检查 `prismd` 与 `PRISM_SVC_SOCKET` |
| `timeout` | 服务在超时内未回复 | 调 `prism_get_overview()` 检查是否假死，不要高频连发相同写请求 |
| `wm_unavailable` | 连不上 `prism-wm` IPC 套接字 | 汇报用户检查 `prism-session-runtime` 与 `$XDG_RUNTIME_DIR/prism-ipc.sock` |
| `wm_command_failed` | WM 拒绝该命令（如不支持 `fold`、或传了非法布局名） | 检查 `op`/`value` 是否在白名单内；若为 `fold` 则直接放弃，不要重试 |
| `launch_failed` | `app_id` 未安装、模块崩溃或超时未达首帧里程碑 | 用 `prism_get_overview()` 核对 `installed_apps` 拼写；若拼写正确则原样汇报 `error.message` |
| `theme_rejected` | 主题 ID 或配色不被接受 | 确认主题 ID 属于 `glass`/`square`/`translucent`/`transparent`，配色属于 `dark`/`light` |
| `compile_error` | `.prism` 语法/类型/资源路径错误 | 按 `error.fix_hint` 的行号列号定位修改（常见：写了 `int` 而不是 `number`、写了 `body` 而不是 `layout`、漏写 Slider 三部件） |
| `unknown_tool` | 工具名拼错 | 只使用 [tools-and-parameters.md](tools-and-parameters.md) 列出的 14 个工具名 |
| `internal_error` | 服务端内部异常 | 原样记录 `error.message` 并调 `prism_get_overview()` 收集现场后汇报用户 |
