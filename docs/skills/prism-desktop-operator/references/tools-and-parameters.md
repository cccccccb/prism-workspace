# `prism-mcp` 全部 24 个工具精确参数与返回值白名单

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
  - `wm.connected`（bool）、`wm.outputs`（显示器分辨率/刷新率）、`wm.tree`（窗口树）、`wm.status`（实时 FPS、帧计数、焦点/呈现性能）、`wm.error`
  - `theme.connected`、`theme.id`、`theme.name`、`theme.color_scheme`、`theme.generation`、`theme.available_themes`（已发现主题及色板元数据列表）
  - `daemon.connected`、`daemon.agent_app_id`、`daemon.allow_system_write`、`daemon.service_count`、`daemon.services`
  - `installed_apps`：已安装应用数组（含 `app_id`、`name`、`version`、`has_lumen_ui`、`capabilities`）
  - `running_apps`：当前运行中且支持自省的 Lumen 实例摘要数组（含 `instance_id`、`app_id`、`app_name`、`pid`、`ir_generation`、`state_revision`、`slot_count`、`action_count`、`semantic_node_count`）

### 2.3 `prism_list_services`
- **入参**：`{ "include_methods": true }`（可选，默认 `true`，返回每个服务的全部 `method_id` 与自动生成的标准 JSON Schema）
- **返回 `result`**：`{ "services": [ { "service_id": 2495241237, "name": "prism.broker", "methods": [...] }, ... ] }`（`service_id` 为服务名稳定哈希值；所有通过 UDS 动态注册的系统服务如 `prism.file_chooser`/`prism.dialog`/`prism.notify`/`prism.launcher` 及第三方应用扩展服务 `app.<app_id>.*` 都会实时出现在列表中，可立刻用 `prism_call_service(service_name=..., method_id=..., payload={...})` 免重编直调）

### 2.4 `prism_get_window_tree`
- **入参**：`{}`
- **返回 `result`**：`{ "outputs": {...}, "tree": {...} }`

### 2.5 `prism_system_info`
- **入参**：`{}`
- **返回 `result`**：
  - `info`：`hostname`、`kernel_release`、`architecture`、`board_model`、`cpu_cores`、`memory_total_kb`、`memory_available_kb`、`uptime_sec`
  - `telemetry`：`cpu_temp_c`、`temp_available`、`temp_warn_c`、`temp_crit_c`、`temp_source`、`health_flags`、`power_health`、`thermal_health`、`under_voltage_now`、`under_voltage_occurred`、`thermal_throttled_now`、`thermal_throttled_occurred`、`battery_present`、`battery_charging`、`battery_percent`、`battery_status`、`telemetry_backend`、`load_avg_1m`、`load_avg_5m`

### 2.6 `prism_inspect_app_ui`（应用内实时语义树、状态槽位与可调动作自省）
- **入参**（均可选，用于定位目标运行中应用实例）：
  - `instance_id`（integer，可选）：优先使用 `prism_launch_app` 返回的精确实例 ID
  - `app_id`（string，可选）：按应用 ID 匹配运行中实例（如 `"prism_notepad"`）
  - 当桌面仅有 1 个运行中的 Lumen 应用时，二者均可省略并自动发现；套接字目录默认为 `$XDG_RUNTIME_DIR/prism/inspect`（可通过 `prism-mcp --inspect-dir <dir>` 覆盖）
- **返回 `result` 关键字段**：
  - `instance_id`、`app_id`、`app_name`、`pid`、`ir_generation`、`state_revision`
  - `slots`：实时状态槽位数组（每项含 `name`、`type`、`is_local`、`value`、`list_count`；单个字符串超过 4096 字节会按 UTF-8 边界截断并附截断后缀）
  - `actions`：精确可调动作契约数组（每项含 `name`、`params: [ { "name": "...", "type": "string|number|bool" } ]`）
  - `semantic_nodes`：无障碍/语义投影节点数组（含 `node_id`、`role`、`label`、`action_name`、`selected`）
- **重要边界**：本工具**不返回**窗口宽高（客户端无法获取窗口尺寸）；查看 BSP 窗口坐标与尺寸请调用 `prism_get_window_tree()`。

### 2.7 `prism_capture_screenshot`（通过单点服务 `prism-captured` 非阻塞截屏，默认落盘免 Base64）
- **架构边界**：`prism-mcp` 本身零 Wayland / 零图像库依赖，仅通过本地 UDS（`$XDG_RUNTIME_DIR/prism/capture.sock` 或 `--capture-socket`）调用由 `prism-session-runtime` 托管的单点 `prism-captured` 服务（支持 16ms 多客户端帧合并 + 多线程并行编码落盘）。
- **入参**（均可选）：
  - `output`（string，可选）：Wayland 输出名（如 `"HEADLESS-1"`、`"HDMI-A-1"`），留空则抓取首个在线输出
  - `delivery`（string，可选，默认 `"file"`）：
    - `"file"`（默认推荐）：原子落盘到 `$XDG_RUNTIME_DIR/prism/screenshots/shot-*.png`（默认滚动保留最近 8 张），JSON-RPC 仅返回 `file_path` 与元数据，**零 Base64 膨胀**
    - `"inline"`：附带标准 MCP `image` 内容块（Base64），未指定 `max_width` 时默认按 `1280` 等比缩放
    - `"both"`：同时落盘并附带 `image` 内容块
  - `format`（string，可选，默认 `"auto"`）：`"auto"`（`file` 默认直写无压缩 `png_fast`，`inline` 若有 `libturbojpeg` 则选 `jpeg` 否则选压缩 `png`）| `"png_fast"` | `"png"` | `"jpeg"`
  - `max_width`（integer，可选）：大于 0 时按去除法单遍盒式滤波等比缩放到 `[64, 7680]`
  - `jpeg_quality`（integer，可选，默认 `85`）：`format="jpeg"` 时的压缩质量（`30..98`）
  - `overlay_cursor`（bool，可选，默认 `true`）：是否把鼠标光标合成进截屏
- **返回**：
  - `content[0]`（text）：统一信封 JSON，`result` 含 `output_name`、`delivery`、`format`、`file_path`、`width`、`height`、`native_width`、`native_height`、`encoded_bytes`、`capture_ms`、`encode_ms`、`total_ms`、`coalesced`、`jpeg_available`、`mime_type`、`image_included`
  - `content[1]`（image，仅当 `delivery` 为 `"inline"` 或 `"both"`）：标准 MCP Base64 图像块

---

## 3. 控制与变更类工具（操作后必须验证）

### 3.1 `prism_launch_app`
- **入参**：
  - `app_id`（string，**必填**）：必须来自 `prism_get_overview().result.installed_apps[*].app_id`（例如 `"prism_notepad"`、`"demo_settings"`、`"demo_player"`）
  - `new_instance`（bool，可选，默认 `false`）：`false` = 已开则激活聚焦，未开则新启；`true` = 强制新开实例
- **返回 `result`**：`app_id`、`instance_id`、`pid`、`milestone`（如 `"FirstPresented"` / `"Activated"`）、`launch_ms`、`detail`、`window_tree`
- **验收标准**：`ok == true && verified == true`

### 3.2 `prism_window_control`（严格枚举白名单 + 精准窗口定位）

- **可选精准定位参数**（适用于 `"focus"`、`"close"`、`"move_workspace"`、`"fullscreen"`，优先级 `node_id > instance_id > app_id`，无需依赖当前焦点）：
  - `node_id`（integer，可选）：来自 `prism_get_window_tree()` 的精确 BSP 节点 `id`
  - `instance_id`（integer，可选）：来自 `prism_launch_app()` / `prism_get_overview()` 的运行中实例 ID
  - `app_id`（string，可选）：按应用 ID 匹配最新映射窗口（如 `"prism_notepad"`）

| `op`（精确字符串） | `value` 是否必填 | `value` 合法值白名单 | 行为与注意事项 |
| :--- | :--- | :--- | :--- |
| `"focus"` | 方向模式必填；传 `node_id`/`instance_id`/`app_id` 时可省略 | `"left"` / `"right"` / `"up"` / `"down"`（也接受 `"h"`/`"l"`/`"k"`/`"j"`） | 移动焦点或跨工作区精准聚焦目标窗口；无相邻窗口时 `wm_reply.status == "no_change"` |
| `"swap"` | **必填** | `"left"` / `"right"` / `"up"` / `"down"` | 与相邻方向窗口交换位置 |
| `"layout"` | **必填** | `"splith"`（水平分屏）/ `"splitv"`（垂直分屏） | 切换当前容器分屏方向；**不支持** `tabbed`/`floating`/`grid` |
| `"workspace"` | **必填** | 工作区名字符串（如 `"1"`、`"2"`） | 切换到指定工作区 |
| `"move_workspace"` | **必填** | 工作区名字符串（如 `"1"`、`"2"`） | 将当前聚焦窗口或指定目标窗口移动到目标工作区 |
| `"fullscreen"` | 可选 | `"on"` / `"off"` / `"toggle"`（留空默认切换） | 切换当前聚焦窗口或指定目标窗口全屏；无目标时返回 `no_change` |
| `"close"` | 不填 | 留空 | 向当前聚焦窗口或指定目标窗口发送关闭请求；无目标时返回 `no_change` |
| `"fold"` | 不填 | 留空 | ⚠️ 当前原生 BSP 窗口未实现，调用会返回 `wm_command_failed`，勿重试 |
| `"get_theme"` | 不填 | 留空 | 查询当前主题、色板与动效包，返回 `status`/`generation`/`id`/`name`/`color_scheme`/`motion_id`/`motion_override` |
| `"list_themes"` | 不填 | 留空 | 扫描 XDG 用户目录与系统目录，返回全部可用主题 `id`/`name`/`extends_id`/`motion_id`/`icon_theme`/`source_root` 与 `palettes[*]`（`id`/`polarity`/`contrast`） |
| `"set_theme"` | **必填** | `list_themes` 返回的任意主题 ID（内置：`"glass"` / `"square"` / `"translucent"` / `"transparent"`，支持 XDG 自定义主题） | 切换全局主题；成功返回 `status: "applied"` 且 `generation` 递增 |
| `"set_color_scheme"` | **必填** | 当前主题支持的任意色板 ID（如 `"dark"` / `"light"` / `"high-contrast-dark"` 等） | 切换全局命名色板 |
| `"list_motions"` | 不填 | 留空 | 扫描 XDG 用户目录与系统目录，返回全部可用动效包 `id`/`extends_id`/`reduced_motion`/`transitions`/`choreographies`/`source_root` |
| `"set_motion"` | **必填** | `list_motions` 返回的任意动效包 ID（内置：`"prism"` / `"subtle"` / `"instant"`，支持 XDG 自定义动效包）或 `"theme"`（清空覆盖、恢复跟随当前主题默认动效） | 独立切换全局动效包；成功返回 `status: "applied"`、`motion_id` 与 `motion_override` |

### 3.5 `prism_input_pointer`（通过单点守护进程 `prism-inputd` 注入虚拟鼠标）
- **入参**：
  - `op`（string，**必填**）：`"move"` | `"click"` | `"double_click"` | `"down"` | `"up"` | `"scroll"`
  - `x`、`y`（integer）：屏幕逻辑像素坐标（与 `prism_get_window_tree()` 一致；`move` 时必填，其它操作可选用于先定位再操作）
  - `button`（string，可选，默认 `"left"`）：`"left"` | `"right"` | `"middle"`
  - `scroll_dx`、`scroll_dy`（number，可选）：`op="scroll"` 时的水平/垂直滚动量

### 3.6 `prism_input_keyboard`（通过 `prism-inputd` 注入虚拟键盘与快捷键）
- **入参**：
  - `op`（string，**必填**）：`"type_text"` | `"key"` | `"shortcut"`
  - `text`（string）：`op="type_text"` 时的 ASCII 文本（支持 `\n` / `\t`；输入中文或 Unicode 请先 `prism_clipboard_set` 再 `shortcut` `ctrl+v`）
  - `key`（string）：`op="key"` / `"shortcut"` 时的按键名（如 `"Return"`、`"Escape"`、`"Tab"`、`"BackSpace"`、`"Left"`、`"F5"` 或单字母/数字 `"v"`）
  - `modifiers`（string[]，可选）：`["shift", "ctrl", "alt", "super"]`

### 3.7 `prism_clipboard_get` / `prism_clipboard_set`（通过 `prism-inputd` 持久化读写 Wayland 剪贴板）
- **`prism_clipboard_get`**：入参 `{ "mime_type": "text/plain;charset=utf-8" }`（可选）；返回 `{ "has_selection", "mime_type", "text", "bytes" }`（上限 1 MiB）
- **`prism_clipboard_set`**：入参 `{ "text": "...", "mime_type": "text/plain;charset=utf-8" }`（`text` 必填，上限 1 MiB）；`prism-inputd` 持续托管该剪贴板数据源直至被新内容覆盖

### 3.3 `prism_invoke_app_action`（按契约触发运行中 Lumen 应用的强类型动作）
- **调用前必做**：必须先调用 `prism_inspect_app_ui()` 确认精确 `action` 名称、参数个数与每个参数的类型，**禁止盲猜**。
- **入参**：
  - `action`（string，**必填**）：与 `prism_inspect_app_ui().result.actions[*].name` 完全一致
  - `args`（array，可选，默认 `[]`）：按顺序传入标量参数（`string` / `number` / `bool`），类型与数量必须严格匹配契约
  - `instance_id`（integer，可选）/ `app_id`（string，可选）：目标运行中实例定位（规则同 `prism_inspect_app_ui`）
- **返回 `result`**：
  - `instance_id`、`app_id`、`action`
  - `before_revision`、`after_revision`、`state_changed`（bool）
  - `snapshot`：动作派发后立刻回读的最新应用快照（结构同 `prism_inspect_app_ui`）
- **验收标准**：`ok == true && verified == true`；若该动作会发起异步 `prismd` 请求导致 `state_changed == false`，需稍后再调 `prism_inspect_app_ui()` 核对最终状态。

### 3.4 `prism_lumen_hot_reload`（运行中 Lumen 应用实时热重载，保留状态且冲突自动回滚）
- **入参**：
  - `instance_id`（integer）或 `app_id`（string）：至少填一项，定位目标运行中实例（建议先从 `prism_get_overview().result.running_apps` 读取精确 `instance_id`）
  - `source`（string）或 `file_path`（string）：**必须且只能提供其中一项**（上限 256 KiB；`file_path` 必须是磁盘普通文件）
  - `uri`（string，可选）：传 `source` 时的虚拟文件名，用于报错定位
- **返回 `result`**：
  - `app_id`、`instance_id`、`before_ir_generation`、`after_ir_generation`、`reloaded`（bool）、`snapshot`（重载后最新语义树与已保留的 `slots`）
- **安全保证**：若新 `.prism` 存在语法错误或与当前运行中 `StateStore` 槽位类型冲突，会返回 `error.code == "hot_reload_failed"` 并**原子回滚保留原 UI 与状态**，绝不崩溃应用。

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

### 4.4 `prism_notify_send` / `prism_notify_close`（发送与关闭桌面通知卡片，绝不抢焦）
- **`prism_notify_send`**：
  - 入参：`title`（string，**必填**）、`message`（string，可选）、`tone`（可选，`"info"` | `"success"` | `"warning"` | `"error"`，默认 `"info"`）、`timeout_ms`（integer，可选，默认 `4000`；`0` 表示常驻，其中 `warning`/`error` 常驻需 `--allow-system-write`）、`replace_key`（string，可选，同 key 替换旧卡片）、`icon`（string，可选）
  - 返回 `result`：`{ "notification_id": 1 }`
- **`prism_notify_close`**：
  - 入参：`{ "notification_id": 1 }`（正整数，来自 `prism_notify_send`）
  - 返回 `result`：`{ "closed": true }`

---

## 5. 开发校验与通用服务直调

### 5.1 `prism_lumen_validate`
- **入参**（二选一，不可同时为空）：
  - 内存源码：`{ "source": "app Demo { ... }", "uri": "demo.prism" }`
  - 磁盘文件：`{ "file_path": "/abs/path/to/app.prism" }`
- **成功**：`ok == true`，`result` 含 `report`（IR 统计：`nodes`、`presets`、`slots`、`actions`、`chunks`、`pir_bytes` 等）以及声明的 **`slots`**（`id`/`name`/`type`/`is_local`）与 **`actions`**（`id`/`name`/`params`）契约明细
- **失败**：`ok == false`，`error.code == "compile_error"`，`error.fix_hint` 给出精确 `line` 和 `column`

### 5.2 `prism_call_service`
- **入参**：`{ "service_name": "prism.system", "method_id": <整数>, "payload": { ... } }`（推荐直接传服务名 `service_name`，也接受传入 `prism_list_services()` 返回的哈希整数 `service_id`）
- **常见内建服务名**：`"prism.broker"`、`"prism.settings"`、`"prism.fs"`、`"prism.file_chooser"`、`"prism.dialog"`、`"prism.notify"`、`"prism.fonts"`、`"prism.system"`、`"prism.apps"`。
- **调用前必做**：先调 `prism_list_services(include_methods=true)` 确认精确 `name` / `service_id`、`method_id` 与请求字段，**禁止靠记忆盲猜数字 ID**。
