# `prism-mcp` 全部 14 个工具精确参数与返回值白名单

> 配套技能：`prism-desktop-operator`。调用任何不熟悉的工具前，直接查本表，**禁止猜测参数名或枚举值**。

---

## 1. 统一返回信封格式

所有工具返回的 `content[0].text` 都是 JSON 字符串，解析后固定符合以下结构：

```json
{
  "ok": true,
  "action": "prism_launch_app",
  "summary": "Launched prism_notepad (instance=1, pid=12345, milestone=FirstPresented).",
  "verified": true,
  "result": { "...": "工具专属结构化数据" },
  "next_suggested_tools": ["prism_get_window_tree() ..."]
}
```

失败时：
```json
{
  "ok": false,
  "action": "prism_settings_set",
  "summary": "...",
  "verified": false,
  "error": {
    "code": "permission_denied",
    "message": "...",
    "recoverable": true,
    "fix_hint": "..."
  }
}
```

---

## 2. 观测与自引导类工具（只读、零副作用）

### 2.1 `prism_read_guide`
- **入参**：`{ "topic": "quickstart" | "lumen-dsl" | "recipes" }`（可选，默认 `"quickstart"`）
- **返回 `result`**：`{ "topic": "...", "uri": "prism://guide/...", "markdown": "..." }`

### 2.2 `prism_get_overview`（每次会话第一步必调）
- **入参**：`{}`
- **返回 `result` 关键字段**：
  - `wm.connected`（bool）、`wm.outputs`（显示器分辨率/刷新率）、`wm.tree`（窗口树）、`wm.error`
  - `theme.connected`、`theme.id`、`theme.name`、`theme.color_scheme`、`theme.generation`
  - `daemon.connected`、`daemon.agent_app_id`、`daemon.allow_system_write`、`daemon.service_count`、`daemon.services`
  - `installed_apps`：数组，每项含 `app_id`、`name`、`version`、`has_lumen_ui`、`capabilities`

### 2.3 `prism_list_services`
- **入参**：`{ "include_methods": true }`（可选，默认 `true`，返回每个服务的全部 `method_id` 与字段说明）
- **返回 `result`**：`{ "services": [ { "service_id": 1, "name": "prism.broker", "methods": [...] }, ... ] }`

### 2.4 `prism_get_window_tree`
- **入参**：`{}`
- **返回 `result`**：`{ "outputs": {...}, "tree": {...} }`

### 2.5 `prism_system_info`
- **入参**：`{}`
- **返回 `result`**：
  - `info`：`hostname`、`kernel_release`、`architecture`、`cpu_cores`、`memory_total_kb`、`memory_available_kb`、`uptime_sec`
  - `telemetry`：`cpu_temp_c`、`temp_available`、`throttled_flags`、`under_voltage_now`、`under_voltage_occurred`、`load_avg_1m`、`load_avg_5m`

---

## 3. 控制与变更类工具（操作后必须验证）

### 3.1 `prism_launch_app`
- **入参**：
  - `app_id`（string，**必填**）：必须来自 `prism_get_overview().result.installed_apps[*].app_id`（例如 `"prism_notepad"`、`"demo_settings"`、`"demo_player"`）
  - `new_instance`（bool，可选，默认 `false`）：`false` = 已开则激活聚焦，未开则新启；`true` = 强制新开实例
- **返回 `result`**：`app_id`、`instance_id`、`pid`、`milestone`（如 `"FirstPresented"` / `"Activated"`）、`launch_ms`、`detail`、`window_tree`
- **验收标准**：`ok == true && verified == true`

### 3.2 `prism_window_control`（严格 9 枚举白名单）

| `op`（精确字符串） | `value` 是否必填 | `value` 合法值白名单 | 行为与注意事项 |
| :--- | :--- | :--- | :--- |
| `"focus"` | **必填** | `"left"` / `"right"` / `"up"` / `"down"`（也接受 `"h"`/`"l"`/`"k"`/`"j"`） | 移动焦点；无相邻窗口或全屏时 `wm_reply.status == "no_change"` |
| `"swap"` | **必填** | `"left"` / `"right"` / `"up"` / `"down"` | 与相邻方向窗口交换位置 |
| `"layout"` | **必填** | `"splith"`（水平分屏）/ `"splitv"`（垂直分屏） | 切换当前容器分屏方向；**不支持** `tabbed`/`floating`/`grid` |
| `"workspace"` | **必填** | 工作区名字符串（如 `"1"`、`"2"`） | 切换到指定工作区 |
| `"fullscreen"` | 不填 | 留空 | 切换当前聚焦窗口全屏；无聚焦窗口时返回 `no_change` |
| `"fold"` | 不填 | 留空 | ⚠️ 当前原生 BSP 窗口未实现，调用会返回 `wm_command_failed`，勿重试 |
| `"get_theme"` | 不填 | 留空 | 查询当前主题与明暗配色，返回 `status`/`generation`/`id`/`name`/`color_scheme` |
| `"set_theme"` | **必填** | `"glass"` / `"square"` / `"translucent"` / `"transparent"` | 切换全局主题；成功返回 `status: "applied"` 且 `generation` 递增 |
| `"set_color_scheme"` | **必填** | `"dark"` / `"light"` | 切换全局明暗配色 |

---

## 4. 沙箱配置与文件工具

### 4.1 `prism_settings_get`
- **入参**：`{ "key": "app.prism.mcp.agent.theme_note" }`（`key` 必填）
- **返回 `result`**：`{ "found": true/false, "entry": { "key": "...", "value_json": "...", "updated_ms": 0 } }`

### 4.2 `prism_settings_set`
- **入参**：
  - `key`（string，必填）：默认仅允许 `app.<agent_app_id>.*`；写 `system.*` 必须由用户以 `--allow-system-write` 启动 `prism-mcp`
  - `value_json`（string，必填）：**必须是合法 JSON 字符串**！
    - 存字符串：`value_json: "\"dark-mode\""`（注意外层和内层双引号！）
    - 存数字：`value_json: "42"`
    - 存布尔：`value_json: "true"`
    - 存对象：`value_json: "{\"enabled\":true}"`
- **返回 `result`**：`{ "written": {...}, "readback": { "found": true, "entry": {...} } }`
- **验收标准**：`ok == true && verified == true`

### 4.3 `prism_fs_list` / `prism_fs_read` / `prism_fs_write`
- 路径全部**相对当前代理沙箱根目录**，**禁止**以 `/` 开头或包含 `..`。
- `prism_fs_list`：`{ "path": "." }`（默认 `"."`）→ 返回 `{ "entries": [ { "name": "...", "is_directory": false, "size_bytes": 12 } ] }`
- `prism_fs_read`：`{ "path": "notes/hello.txt" }` → 返回 `{ "content": "...", "size_bytes": 12, "mtime_ms": ... }`
- `prism_fs_write`：`{ "path": "notes/hello.txt", "content": "Hello" }`（自动创建父目录、原子写入）→ 返回 `{ "bytes_written": 5, "mtime_ms": ... }`

---

## 5. 开发校验与通用服务直调

### 5.1 `prism_lumen_validate`
- **入参**（二选一，不可同时为空）：
  - 内存源码：`{ "source": "app Demo { ... }", "uri": "demo.prism" }`
  - 磁盘文件：`{ "file_path": "/abs/path/to/app.prism" }`
- **成功**：`ok == true`，`result` 含 IR 统计（`nodes`、`presets`、`slots`、`actions`、`chunks`、`pir_bytes`）
- **失败**：`ok == false`，`error.code == "compile_error"`，`error.fix_hint` 给出精确 `line` 和 `column`

### 5.2 `prism_call_service`
- **入参**：`{ "service_id": <整数>, "method_id": <整数>, "payload": { ... } }`
- **常见内建 ServiceId**：`1 = prism.broker`、`2 = prism.settings`、`3 = prism.fs`、`4 = prism.system`、`5 = prism.apps`。
- **调用前必做**：先调 `prism_list_services(include_methods=true)` 确认精确 `method_id` 与请求字段，**禁止靠记忆盲猜数字 ID**。
