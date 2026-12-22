# Prism MCP 手把手操作配方与 16 类错误恢复手册

> 配套技能：`prism-desktop-operator`。精确参数白名单见 [tools-and-parameters.md](tools-and-parameters.md)。

---

## 1. 9 套端到端手把手配方（照着每一步做，不要跳步）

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
2. 从返回列表里复制精确的服务名 `name`（或哈希 `service_id`）、数字 `method_id` 和请求 DTO 字段名。
3. 调 `prism_call_service(service_name="prism.xxx", method_id=..., payload={...})`（或传 `service_id=...`）并核对返回。

### 配方 7：应用内语义自省与触发动作闭环（Launch → Inspect → Invoke → Close）
1. 启动目标应用：`prism_launch_app(app_id="prism_notepad")`，记录 `result.instance_id` 并确认 `verified == true`。
2. 自省内部状态与动作契约：`prism_inspect_app_ui(instance_id=<id>)`。
   - 从 `result.actions` 中确认目标动作的精确名称与参数类型（例如 `new_doc()` 无参、`select_page(index: number)` 传数字）。
   - 记录当前 `result.state_revision` 与关键 `result.slots` 值。
3. 触发动作：`prism_invoke_app_action(instance_id=<id>, action="new_doc", args=[])`。
   - 核对 `ok == true && verified == true && result.dispatched == true`。
   - 检查 `result.state_changed`、`result.after_revision` 及 `result.snapshot.slots`；若为异步动作，稍后再调 `prism_inspect_app_ui(instance_id=<id>)` 复验。
4. 如需整理工作区或收尾关窗：调用 `prism_window_control(op="move_workspace", value="2")` 或 `prism_window_control(op="close")`，再用 `prism_get_window_tree()` 核对最新窗口树。

### 配方 8：实时热重载 UI + 视觉截屏验收闭环
1. 调 `prism_get_overview()`，从 `result.running_apps` 查出目标运行实例的 `instance_id`（未启动则先调 `prism_launch_app`）。
2. 修改 `.prism` 后先跑 `prism_lumen_validate(source=...)` 或 `file_path=...` 确认 0 编译错误。
3. 调 `prism_lumen_hot_reload(instance_id=<id>, file_path="/abs/path/app.prism")`（或 `source="..."`）。
   - 核对 `ok == true && verified == true && result.reloaded == true` 且 `after_ir_generation > before_ir_generation`。
   - 确认 `result.snapshot.slots` 中原有运行态数据已完整保留。
4. 调 `prism_capture_screenshot()`（本地 Agent 默认 `delivery="file"` 读取 `result.file_path` 零 Base64 开销；纯远端视觉客户端传 `delivery="inline"`）核对排版、对比度、窄窗裁切与文字清晰度。

### 配方 9：发送系统桌面通知与操控系统模态弹窗（`prism.notify` / `prism.dialog`）
1. 发送一条不抢焦的桌面通知：`prism_notify_send(title="构建完成", message="已导出 12 个文件", tone="success", timeout_ms=4000)`，记录返回的 `result.notification_id` 并确认 `ok == true && verified == true`。
2. 如需提前关闭该通知，调用 `prism_notify_close(notification_id=<id>)`。
3. 当被操作应用弹出系统模态对话框（如未保存关闭时的 `prism.dialog`）或文件选择器（`prism.file_chooser`）时，先用 `prism_get_overview()` / `prism_capture_screenshot()` 确认弹窗已出现，再通过 `prism_input_keyboard(op="key", key="Return" | "Escape")` 或 `prism_input_pointer(op="click", x=..., y=...)` 完成交互，最后用 `prism_inspect_app_ui()` 核对应用状态已更新。

---

## 2. 全 16 类错误码精确恢复决策表

| `error.code` | 真实含义 | 立刻执行的恢复动作 |
| :--- | :--- | :--- |
| `invalid_argument` | 漏填必填参数、`op` 不在 11 个白名单内、`value` 为空或 `value_json` 不是合法 JSON | 查 [tools-and-parameters.md](tools-and-parameters.md) 修正参数后重试（最多 2 次） |
| `not_found` | 沙箱文件不存在、指南主题名错误或配置键未找到 | 先用 `prism_fs_list(path=".")` 核实目录内容；指南仅支持 `quickstart`/`lumen-dsl`/`recipes` |
| `permission_denied` | 1）尝试写 `system.*` 但未给 `prism-mcp` 加 `--allow-system-write`；2）越权读写非当前沙箱路径；3）`prism-mcp` 与 `prismd` 不在同一安装目录的 `bin/` 下 | 普通配置改写 `app.<agent_app_id>.*`；文件只写相对路径；若确需写 `system.*` 请用户用 `--allow-system-write` 启动 `prism-mcp`；若连普通查询都报 `permission_denied`，检查 `prism-mcp` 与 `prismd` 是否在同一 `bin/` 目录（或给 `prismd` 传 `--dev-client-bin <prism-mcp路径>`） |
| `unavailable` | 连不上 `prismd` 套接字 | 停止写操作，调 `prism_get_overview()` 记录 `daemon.error`，汇报用户检查 `prismd` 与 `PRISM_SVC_SOCKET` |
| `timeout` | 服务在超时内未回复 | 调 `prism_get_overview()` 检查是否假死，不要高频连发相同写请求 |
| `wm_unavailable` | 连不上 `prism-wm` IPC 套接字 | 汇报用户检查 `prism-session-runtime` 与 `$XDG_RUNTIME_DIR/prism-ipc.sock` |
| `wm_command_failed` | WM 拒绝该命令（如不支持 `fold`、或传了非法布局名） | 检查 `op`/`value` 是否在白名单内；若为 `fold` 则直接放弃，不要重试 |
| `launch_failed` | `app_id` 未安装、模块崩溃或超时未达首帧里程碑 | 用 `prism_get_overview()` 核对 `installed_apps` 拼写；若拼写正确则原样汇报 `error.message` |
| `theme_rejected` | 主题 ID 或配色不被接受 | 确认主题 ID 属于 `glass`/`square`/`translucent`/`transparent`，配色属于 `dark`/`light` |
| `compile_error` | `.prism` 语法/类型/资源路径错误 | 按 `error.fix_hint` 的行号列号定位修改（常见：写了 `int` 而不是 `number`、写了 `body` 而不是 `layout`、使用了已禁用的 `@viewport.*`、漏写 Slider 三部件） |
| `app_inspect_unavailable` | 找不到运行中的 Lumen 应用自省套接字、实例未启动、或实例已退出 | 先用 `prism_get_overview()` 查看 `running_apps`，或 `prism_launch_app()` 启动后传入精确 `instance_id`；检查 `$XDG_RUNTIME_DIR/prism/inspect`（或 `--inspect-dir`） |
| `action_failed` | `prism_invoke_app_action` 传入了不存在的 `action` 名、参数个数不匹配或参数类型不匹配 | 立刻调用 `prism_inspect_app_ui()` 核对精确的 `actions[*].name` 与 `params[*].type` 后修正重试（最多 2 次） |
| `hot_reload_failed` | `prism_lumen_hot_reload` 遇到 `.prism` 语法错误、文件非法/超 256 KiB、或与现存 `StateStore` 槽位类型冲突（旧 UI 已自动回滚保留） | 先调 `prism_lumen_validate(...)` 修正语法或保持既有槽位类型一致后再重试 |
| `screenshot_failed` | 连不上 `prism-captured` 套接字、未找到指定输出名、或请求 `jpeg` 时当前构建未启用 `libturbojpeg` | 确认 `prism-captured` 正在运行（`$XDG_RUNTIME_DIR/prism/capture.sock` 或 `--capture-socket`），调 `prism_get_overview()` 核对 `wm.outputs` 输出名 |
| `input_failed` | 连不上 `prism-inputd` 套接字、`type_text` 含非 ASCII 字符、或按键名无效 | 确认 `prism-inputd` 正在运行（`$XDG_RUNTIME_DIR/prism/input.sock`）；输入中文/Unicode 请改用 `prism_clipboard_set` + `shortcut` `ctrl+v` |
| `clipboard_failed` | Wayland 剪贴板读取超时、超过 1 MiB 上限或当前选中内容非文本 MIME | 核对 `prism-inputd` 在线且目标应用支持 `text/plain;charset=utf-8` 文本剪贴板 |
| `unknown_tool` | 工具名拼错 | 只使用 [tools-and-parameters.md](tools-and-parameters.md) 列出的 24 个工具名 |
| `internal_error` | 服务端内部异常 | 原样记录 `error.message` 并调 `prism_get_overview()` 收集现场后汇报用户 |
