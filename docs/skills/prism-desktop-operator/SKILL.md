---
name: prism-desktop-operator
description: Operate, inspect, diagnose, and automate the live Prism desktop environment through prism-mcp (Wayland compositor, launcher, prismd services, sandboxed settings/files, theme control, and Lumen UI validation). Use whenever acting on a running Prism session or guiding an AI agent connected to prism-mcp.
---

# Prism 桌面操控与诊断手册（`prism-desktop-operator`）

> 面向**从未接触过 Prism 的执行者 / AI**。本文只讲**怎么调用、传什么参数、看什么返回值、如何验证成功**，不讲底层实现原理。

---

## 🚨 STOP：动手前强制执行（禁止跳过、禁止盲猜）

在你发出**任何修改类调用**（启动应用、改窗口布局、切主题、写配置、写文件、调服务）之前，**必须**按顺序完成以下 3 件事：

1. **先查全景，绝不盲猜环境**：必须先调用 `prism_get_overview()`，拿到真实返回值后，再决定下一步。
   - **禁止**跳过 `prism_get_overview()` 直接猜测 `app_id`、窗口是否存在或服务是否在线。
2. **不确定的参数，先查表再传**：调用 `prism_window_control`、`prism_settings_set`、`prism_call_service` 之前，必须核对 [参数与返回值精确手册](references/tools-and-parameters.md)；绝不按 i3/Sway/Hyprland/Linux 经验自己造参数名。
3. **只看工具真实输出，禁止脑补**：每一步必须检查返回 JSON 里的 `"ok"`、`"verified"`、`"error"`；如果 `verified` 是 `false`，**绝对不许**向用户汇报“已完成”。

---

## ❌ 高危“自作聪明”黑名单（最容易犯的 10 个错）

| ❌ 错误做法（自作聪明 / 凭经验瞎猜） | ✅ 唯一正确做法 |
| :--- | :--- |
| 盲猜应用名：`app_id="notepad"` / `"settings"` / `"player"` | 先从 `prism_get_overview()` 的 `result.installed_apps[*].app_id` 读取精确 ID（如 `prism_notepad`、`demo_settings`、`demo_player`） |
| 乱编 `prism_window_control` 的 `op`：`op="split"` / `"theme"` / `"tile"` / `"kill"` | `op` 只接受 **12 个固定值**：`focus` / `swap` / `workspace` / `move_workspace` / `layout` / `fold` / `fullscreen` / `close` / `get_theme` / `list_themes` / `set_theme` / `set_color_scheme` |
| 乱编 `layout` 的 `value`：`value="tabbed"` / `"grid"` / `"floating"` | `layout` 只接受 `splith`（水平分屏）或 `splitv`（垂直分屏） |
| 反复重试 `op="fold"` | 当前原生 BSP 窗口尚未实现 `fold`（调用会返回 `wm_command_failed`），不要死循环重试 |
| 盲猜应用内 `action` 名或参数类型直接调 `prism_invoke_app_action` | **必须先调 `prism_inspect_app_ui(instance_id=...)`** 读取精确 `actions[*].name` 与 `params[*].type`（例如 `demo_settings` 的 `select_page` 接收 `number` 索引而非字符串） |
| 试图从 `prism_inspect_app_ui` 获取窗口宽高 | 客户端无法也不允许感知窗口尺寸；查询窗口矩形几何**必须**用 `prism_get_window_tree()`（由 Wayland 合成器 BSP 计算） |
| 写配置时漏掉 JSON 引号：`value_json="hello"` | `value_json` **必须是合法 JSON 文本**：字符串必须带双引号 `"\"hello\""`，数字 `"42"`，布尔 `"true"` |
| 直接写 `system.xxx` 键，报错后忽略或假装成功 | 默认只能写 `app.<agent_app_id>.*`（默认 `app.prism.mcp.agent.*`）；写 `system.*` 会返回 `permission_denied`，必须明确告知用户需加 `--allow-system-write` 启动 `prism-mcp` |
| 启动应用后只看 `ok: true` 不管 `verified` | 必须同时确认 `ok == true` **且** `verified == true`，并随后调用 `prism_get_window_tree()` 核对窗口几何 |
| 自己写 Python/Shell 脚本直连 `prismd.sock` 调服务或伪造身份 | 外部未授权脚本直连会被直接拒掉（`permission_denied`）；操作 `prismd` 必须直接调用 `prism-mcp` 提供的工具，且确保 `prism-mcp` 与 `prismd` 来自同一安装目录的 `bin/` |
| 用 `prism_fs_*` 写绝对路径 `/etc/foo` 或 `../escape` | `prism_fs_*` 只接受相对沙箱根目录的路径（如 `"notes/a.txt"`），含 `..` 或绝对路径会被拒绝 |

---

## 标准三步作业流（每项任务必须走完）

### 第 1 步：Observe（先看现状）
- 调用 `prism_get_overview()`，检查 4 个事实：
  1. `result.wm.connected == true`（桌面合成器在线）
  2. `result.daemon.connected == true`（后端服务在线）
  3. `result.daemon.agent_app_id`（记住它，后面写配置要用 `app.<这个值>.<key>`）
  4. `result.installed_apps`（已安装应用 ID）与 `result.running_apps`（当前在线可自省实例的 `instance_id`/`app_id`/`pid`/`ir_generation`）及 `result.wm.status`（实时 FPS 等状态）
- 如果要调 `prism_call_service`，必须先调用 `prism_list_services(include_methods=true)` 查清 `name`（或哈希 `service_id`）、`method_id` 和精确请求字段名。

### 第 2 步：Act（一次做一个明确动作）
- 查指南：`prism_read_guide(topic="quickstart" | "lumen-dsl" | "recipes")`
- 启动应用：`prism_launch_app(app_id="<真实ID>", new_instance=false)`
- 自省应用内部 UI：`prism_inspect_app_ui(instance_id=<id>)`（读取 `slots`、`actions`、`semantic_nodes`）
- 触发应用内动作：`prism_invoke_app_action(instance_id=<id>, action="<精确动作名>", args=[...])`
- 实时热重载 UI：`prism_lumen_hot_reload(instance_id=<id>, source=... | file_path=...)`（保留 `StateStore`，冲突自动回滚）
- 截取实时画面：`prism_capture_screenshot(delivery="file" | "inline" | "both", max_width=...)`（默认 `"file"` 零 Base64 开销落盘返回 `file_path`；远端纯 MCP 视觉模型传 `"inline"`）
- 控窗口 / 切主题 / 关窗：`prism_window_control(op="<12个枚举之一>", value="<精确值>", node_id|instance_id|app_id=...)`（`focus`/`close`/`move_workspace`/`fullscreen` 支持按 `node_id`/`instance_id`/`app_id` 精准指定目标窗口；`list_themes` 可查全部可用主题与色板）
- 通用输入与剪贴板：`prism_input_pointer(op=..., x=..., y=...)` / `prism_input_keyboard(op=..., text|key=..., modifiers=[...])` / `prism_clipboard_get()` / `prism_clipboard_set(text=...)`
- 读写沙箱配置：`prism_settings_get(key=...)` / `prism_settings_set(key=..., value_json=...)`
- 读写沙箱文件：`prism_fs_list(path=".")` / `prism_fs_read(path=...)` / `prism_fs_write(path=..., content=...)`
- 发送/关闭桌面通知：`prism_notify_send(title=..., message=..., tone="info|success|warning|error", timeout_ms=4000)` / `prism_notify_close(notification_id=...)`
- 校验 UI 源码：`prism_lumen_validate(source=...)` 或 `prism_lumen_validate(file_path="/abs/path/app.prism")`

### 第 3 步：Verify（必须拿到客观回验证据）
- **启动应用后**：确认返回 `ok == true && verified == true`，且记录 `result.instance_id`、`result.pid`、`result.milestone`；再调 `prism_get_window_tree()` 确认视图出现在树里。
- **触发应用动作后**：核对 `result.dispatched == true`，并检查 `result.before_revision` → `result.after_revision`、`result.state_changed` 以及 `result.snapshot.slots`；若该动作触发了异步 `prismd` 后台请求（`state_changed == false`），需再次调用 `prism_inspect_app_ui()` 回读最终状态。
- **改布局 / 聚焦 / 切工作区 / 移动工作区 / 关窗后**：调用 `prism_get_window_tree()` 检查最新窗口位置与焦点；注意若 `wm_reply.status == "no_change"`，说明当前没有可切换目标（例如只有一个窗口或处于全屏），要如实汇报，不要误判为已切换。
- **切主题 / 配色后**：核对返回 `result.status == "applied"` 或 `"current"`，以及 `result.id`、`result.color_scheme`、`result.generation`。
- **写配置后**：核对 `verified == true` 且 `result.readback.found == true`。
- **写文件后**：记录 `result.bytes_written`，关键任务再用 `prism_fs_read` 回读比对内容一致。

---

## 遇到报错怎么处理（严禁吞错或乱猜）

所有工具无论成功还是失败，都返回统一 JSON 信封：
- 成功：`{ "ok": true, "action": "...", "summary": "...", "verified": true/false, "result": {...}, "next_suggested_tools": [...] }`
- 失败：`{ "ok": false, "action": "...", "summary": "...", "verified": false, "error": { "code": "...", "message": "...", "recoverable": true/false, "fix_hint": "..." } }`

**处理铁律**：
1. 看到 `"ok": false`，**第一时间读 `error.code` 和 `error.fix_hint`**。
2. 对照 [操作配方与 16 类错误恢复表](references/recipes.md) 执行标准恢复动作。
3. 同一错误最多按 `fix_hint` 修正重试 2 次；仍失败时，立刻停止盲试，如实向用户汇报 `error.code`、`error.message` 和已做的排查证据。

---

## 必须按需查阅的详细手册

- **24 个工具完整入参、合法枚举白名单与真实返回示例**：[references/tools-and-parameters.md](references/tools-and-parameters.md)（调用任何不熟悉的工具前**必读**）
- **9 套端到端手把手配方 + 18 类错误码恢复表**：[references/recipes.md](references/recipes.md)

---

## 🏁 交付退出门禁（全部满足才能回复“已完成”）

- [ ] 本次会话已调用过 `prism_get_overview()`，未凭空猜测 `app_id` 或服务状态。
- [ ] 每个写/启/控操作都核对了 `ok == true` 与 `verified == true`（或回查了 `prism_get_window_tree` / `prism_fs_read`）。
- [ ] 向用户汇报时附带了真实观测数据（如 `instance_id`、`pid`、`generation`、`bytes_written`、窗口坐标或 `error.code`），无任何编造内容。
