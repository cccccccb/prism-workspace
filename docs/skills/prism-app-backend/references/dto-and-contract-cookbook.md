# `prismc emit-cpp` 契约映射与 `prism_backend_sdk` 精确 DTO 速查手册

> 配套技能：`prism-app-backend`。写 C++ 业务代码前直接查本表，**禁止靠记忆猜生成方法名或 DTO 字段名**。

---

## 1. `app.prism` 到生成头文件 `*_contract.hpp` 的精确映射规则

当你把 `app.prism` 交给 `prism_add_lumen_app`（或手动运行 `prismc emit-cpp`）时，会自动生成 `<CONTRACT_HEADER>`，规则 100% 确定：

| `app.prism` 声明 | 生成的 C++ 名称与类型 | 使用方式 |
| :--- | :--- | :--- |
| `state { title: string = "" }` | `LocalSlot::Title` + `bool SetTitle(std::string_view)` | `writer_.SetTitle("Hello");` |
| `state { item_count: number = 0 }` | `LocalSlot::ItemCount` + `bool SetItemCount(double)` | `writer_.SetItemCount(3.0);` |
| `state { is_busy: bool = false }` | `LocalSlot::IsBusy` + `bool SetIsBusy(bool)` | `writer_.SetIsBusy(true);` |
| `state { docs: list<DocItem> = [] }` | `struct DocItem { ... }` + `LocalSlot::Docs` + `bool SetDocs(std::span<const DocItem>)` | 构造 `std::vector<DocItem>` 后 `writer_.SetDocs(vec);` |
| `actions { save_as() }` | `LocalAction::SaveAs` | 在 `OnTypedAction` 静态表里分发 |
| `actions { edit_doc(id: number, text: string) }` | `LocalAction::EditDoc`（`param_count = 2`） | 用 `Contract::Decoder::ReadArg` 解包 `args[0]`、`args[1]` |

> ⚠️ **snake_case 自动转 PascalCase**：`show_doc_list` → `SetShowDocList`；`toggle_video_mode` → `LocalAction::ToggleVideoMode`。
> ⚠️ **不要命名 `count`**：生成的 `enum class LocalSlot` 和 `LocalAction` 末尾都会自动加哨兵 `Count = N`，起名 `count` 会触发 C++ 重定义报错！

### 1.1 安全读取 `OnTypedAction` 参数（必须使用 `Contract::Decoder::ReadArg`）

```cpp
void MyApp::HandleEditDoc(std::span<const PrismValueV1> args)
{
    if (args.size() < 2) {
        return;
    }

    std::int64_t doc_id = 0;
    std::string_view text;
    if (!Contract::Decoder::ReadArg(args[0], doc_id) ||
        !Contract::Decoder::ReadArg(args[1], text)) {
        return;
    }

    // 使用 doc_id 和 text（如需长期持有，请转为 std::string 复制）
}
```
`Contract::Decoder::ReadArg` 重载支持：`std::string_view`、`double`、`std::int64_t`、`bool`、`std::uint32_t`（颜色 RGBA）。

---

## 2. `prism_backend_sdk` 全部服务精确方法与 DTO 字段字典

头文件：`#include "prism/app/backend_sdk.hpp"`。
所有异步回调都接收 `prism::app::ServiceResult<ReplyDto>`，它固定包含 4 个成员：
- `res.Ok()`（`res.status == prism::svc::Status::Ok`）
- `res.status`（`prism::svc::Status`）
- `res.value`（`ReplyDto` 结构体）
- `res.diagnostic`（错误说明 `std::string`）

### 2.1 `SettingsClient`（需权限 `settings.read` / `settings.write`）

| 方法 | 参数 | 返回 `res.value` 精确字段 |
| :--- | :--- | :--- |
| `Get(key, cb)` | `std::string key`（普通应用用 `app.<app_id>.*`） | `SettingsGetReplyDto`：`bool found`、`entry.key`、`entry.value_json`、`entry.updated_ms` |
| `Set(key, value_json, cb)` | `key` + **合法 JSON 字符串** `value_json` | `SettingsGetReplyDto`：`found`、`entry.{key, value_json, updated_ms}` |
| `Remove(key, cb)` | `std::string key` | `SettingsGetReplyDto` |
| `ListPrefix(prefix, limit, cb)` | `std::string prefix`, `std::uint32_t limit` | `SettingsListReplyDto`：`std::vector<SettingsEntryDto> entries` |
| `SubscribeChanged(prefix, cb)` | 返回 **`ScopedSubscription`**（必须存成员变量！） | 事件 `SettingsChangedEventDto`：`key`、`value_json`、`removed`、`updated_ms` |

**可直接复制的读写片段**：
```cpp
// 1. 头文件里声明具名接收器与 CallGuard 成员（绝不丢弃 CallGuard！）
struct LoadReceiver {
    MyApp *self;
    void operator()(prism::app::ServiceResult<prism::svc::SettingsGetReplyDto> res) const
    {
        self->OnLoaded(std::move(res));
    }
};
prism::app::CallGuard load_call_;

// 2. 发起读取
if (services_.Available()) {
    load_call_ = settings_svc_.Get("app.my_app.theme_note", LoadReceiver{this});
}

// 3. 处理回执（注意真实路径是 res.value.entry.value_json！）
void MyApp::OnLoaded(prism::app::ServiceResult<prism::svc::SettingsGetReplyDto> res)
{
    if (res.Ok() && res.value.found) {
        saved_json_ = res.value.entry.value_json;
    }
}
```

### 2.2 `FsClient`（需权限 `fs.read` / `fs.write`，路径相对应用沙箱根）

| 方法 | 参数 | 返回 `res.value` 精确字段 |
| :--- | :--- | :--- |
| `ReadText(path, cb)` | `std::string path`（禁止绝对路径与 `..`） | `FsReadTextReplyDto`：`std::string content`、`std::uint64_t size_bytes`、`mtime_ms` |
| `WriteAtomic(path, content, cb, create_parents=true)` | `path`, `content` | `FsWriteAtomicReplyDto`：`std::uint64_t bytes_written`、`mtime_ms` |
| `Stat(path, cb)` | `std::string path` | `FsStatReplyDto`：`bool exists`、`is_directory`、`is_regular_file`、`size_bytes`、`mtime_ms` |
| `ListDir(path, cb)` | `std::string path`（根目录传 `"."`） | `FsListDirReplyDto`：`std::vector<FsDirEntryDto> entries`（每项含 `name`、`is_directory`、`size_bytes`） |
| `OpenFd(path, writable, cb)` | `path`, `bool writable` | `FsOpenFdReplyDto`：`size_bytes`、`writable`（fd 在 `res.attached_fd`，用完必须 `::close`） |

### 2.3 `SystemClient`（需权限 `system.info`）

| 方法 | 返回 `res.value` 精确字段 |
| :--- | :--- |
| `GetInfo(cb)` | `SystemInfoReplyDto`：`hostname`、`kernel_release`、`architecture`、`cpu_cores`、`memory_total_kb`、`memory_available_kb`、`uptime_sec` |
| `GetTelemetry(cb)` | `SystemTelemetryReplyDto`：`cpu_temp_c`、`temp_available`、`throttled_flags`、`under_voltage_now`、`under_voltage_occurred`、`load_avg_1m`、`load_avg_5m` |
| `GetClock(cb)` | `SystemClockReplyDto`：`wall_epoch_ms`、`monotonic_ms` |

### 2.4 `AppsClient`（需权限 `apps.read` / `apps.launch`）

| 方法 | 返回 `res.value` 精确字段 |
| :--- | :--- |
| `ListInstalled(cb)` | `AppsListInstalledReplyDto`：`std::vector<InstalledAppDto> apps`（每项含 `app_id`、`name`、`version`、`has_lumen_ui`、`capabilities`） |
| `Launch(app_id, cb)` | `AppsLaunchReplyDto`：`bool queued`、`std::uint64_t launch_request_id` |

### 2.5 `BrokerClient`（需权限 `broker.inspect`）

| 方法 | 返回 `res.value` 精确字段 |
| :--- | :--- |
| `ListServices(cb)` | `BrokerListServicesReplyDto`：`std::vector<BrokerServiceSummaryDto> services` |
| `Describe(service_id, cb)` | `BrokerDescribeReplyDto`：`service_id`、`name`、`methods` |
| `GetAuditLog(cb)` | `BrokerAuditLogReplyDto`：`std::vector<BrokerAuditEntryDto> entries` |
