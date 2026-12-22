# `prismc emit-cpp` 契约映射与 `MessageBus` 精确协议字典

> 配套技能：`prism-app-backend`。写 C++ 业务代码前直接查本表，**禁止靠记忆猜生成方法名或协议结构体字段名**。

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

## 2. `MessageBus` 统一收发方式与全服务精确协议字典

- 总线头文件：`#include "prism/app/message_bus.hpp"`（由 `prism_app_ipc` 自动链接，零 `prismd` 服务端依赖）。
- 服务协议头文件：用到哪个服务就按需 `#include "prism/protocols/<service>.hpp"`。
- 统一 3 个入口：
  - `prism::app::CallGuard guard = bus_.Send(RequestStruct{...}, callback);`（发请求，**返回值必须存类成员**）
  - `prism::app::ScopedSubscription sub = bus_.Subscribe(TopicStruct{...}, callback);`（订阅事件，**返回值必须存类成员**）
  - `std::string handle = bus_.ExportParentWindow();`（导出当前应用父窗口句柄，供跨进程弹窗如文件选择器绑定）
- 所有 `Send` 回调统一接收 `prism::app::ServiceResult<typename Req::Reply>`，固定包含 5 个成员：
  - `res.Ok()`（`res.status == prism::svc::Status::Ok`）
  - `res.status`（`prism::svc::Status`）
  - `res.value`（对应 `Reply` 结构体）
  - `res.diagnostic`（错误说明 `std::string`）
  - `res.attached_fd`（文件描述符，未附带时为 `-1`，非负时用完必须 `::close`）

### 2.1 `prism.settings`（`#include "prism/protocols/settings.hpp"`，需权限 `settings.read` / `settings.write`）

命名空间：`prism::proto::settings`

| 请求 / 订阅结构体 | 请求字段 | 回执 / 事件类型及精确字段 |
| :--- | :--- | :--- |
| `Get` | `key`（普通应用用 `app.<app_id>.*`） | `GetReply`：`bool found`、`entry.key`、`entry.value_json`、`entry.updated_ms` |
| `Set` | `key`、`value_json`（**合法 JSON 字符串**） | `GetReply`：`found`、`entry.{key, value_json, updated_ms}` |
| `Remove` | `key` | `GetReply` |
| `ListPrefix` | `prefix`、`limit`（默认 `128`） | `ListReply`：`std::vector<Entry> entries` |
| `WatchChanged`（用 `bus_.Subscribe`） | `prefix` | 事件 `ChangedEvent`：`key`、`value_json`、`removed`、`updated_ms` |

**可直接复制的读写片段**：
```cpp
#include "prism/app/message_bus.hpp"
#include "prism/protocols/settings.hpp"

// 1. 头文件里声明 MessageBus、具名接收器与 CallGuard 成员（绝不丢弃 CallGuard！）
struct LoadReceiver {
    MyApp *self;
    void operator()(prism::app::ServiceResult<prism::proto::settings::GetReply> res) const
    {
        self->OnLoaded(std::move(res));
    }
};
prism::app::MessageBus bus_;
prism::app::CallGuard load_call_;

// 2. 发起读取（注意：类内必须实现 OnServiceReply/OnServiceEvent 转发给 bus_！）
if (bus_.Available()) {
    load_call_ = bus_.Send(prism::proto::settings::Get{.key = "app.my_app.theme_note"},
                           LoadReceiver{this});
}

// 3. 处理回执（注意真实路径是 res.value.entry.value_json！）
void MyApp::OnLoaded(prism::app::ServiceResult<prism::proto::settings::GetReply> res)
{
    if (res.Ok() && res.value.found) {
        saved_json_ = res.value.entry.value_json;
    }
}
```

### 2.2 `prism.fs`（`#include "prism/protocols/fs.hpp"`，需权限 `fs.read` / `fs.write`）

命名空间：`prism::proto::fs`。应用沙箱目录内的相对路径操作：

| 请求结构体 | 请求字段 | 回执类型及精确字段 |
| :--- | :--- | :--- |
| `ReadText` | `path`（相对路径，禁止 `/` 开头与 `..`） | `ReadTextReply`：`std::string content`、`std::uint64_t size_bytes`、`mtime_ms` |
| `WriteAtomic` | `path`、`content`、`create_parents`（默认 `true`） | `WriteAtomicReply`：`std::uint64_t bytes_written`、`mtime_ms` |
| `Stat` | `path` | `StatReply`：`bool exists`、`is_directory`、`is_regular_file`、`size_bytes`、`mtime_ms` |
| `ListDir` | `path`（根目录传 `"."`） | `ListDirReply`：`std::vector<DirEntry> entries`（含 `name`、`is_directory`、`size_bytes`） |
| `OpenFd` | `path`、`bool writable` | `OpenFdReply`：`size_bytes`、`writable`（fd 在 `res.attached_fd`，用完必须 `::close`） |

通过 `prism.file_chooser` 拿到 `grant_id` 后读写用户选择的文件/目录（不要拼宿主机绝对路径）：

| 请求结构体 | 请求字段 | 回执类型及精确字段 |
| :--- | :--- | :--- |
| `ReadGrantedText` | `grant_id`、`sub_path`（可选，选目录时用） | `ReadTextReply`：`content`、`size_bytes`、`mtime_ms` |
| `WriteGrantedAtomic` | `grant_id`（需 `writable=true`）、`content`、`sub_path`（可选）、`create_parents`（默认 `false`） | `WriteAtomicReply`：`bytes_written`、`mtime_ms` |
| `OpenGrantedFd` | `grant_id`、`writable`、`sub_path`（可选；音视频/大文件推荐） | `OpenFdReply`：`size_bytes`、`writable`（fd 在 `res.attached_fd`，用完必须 `::close`） |
| `ListGrantedDir` | `grant_id`、`sub_path`（可选） | `ListDirReply`：`entries`（含 `name`、`is_directory`、`size_bytes`） |

### 2.3 `prism.file_chooser`（`#include "prism/protocols/file_chooser.hpp"`，需权限 `file_chooser.use`；保存还需 `fs.write`）

命名空间：`prism::proto::file_chooser`

| 类型 | 精确字段与取值 |
| :--- | :--- |
| `Mode` | `OpenFile`（单选）、`OpenFiles`（多选）、`SaveFile`（保存，支持同名确认）、`SelectFolder`（选目录） |
| `Open`（请求） | `mode`（`static_cast<std::uint8_t>(Mode::...)`）、`title`、`accept_label`、`parent_window`（**必填 `bus_.ExportParentWindow()`**）、`initial_dir_token`（`"home"`/`"documents"`/`"downloads"`/`"pictures"`/`"music"`/`"videos"`/`"last"`）、`suggested_name`（SaveFile 默认文件名）、`filters`（`std::vector<FileFilter>`，每项 `{label, globs, mime_types}`）、`max_items`（多选上限）、`request_write`（打开后是否希望允许直接保存） |
| `Cancel`（请求） | `request_id`（取消在途文件选择请求）→ 回执 `CancelReply { bool cancelled; }` |
| `OpenReply`（回执） | `bool accepted`、`std::vector<GrantedFileItem> items` |
| `GrantedFileItem` | `grant_id`（直接传给 `proto::fs::*Granted*`）、`display_name`（给界面显示的文件名）、`mime_type`、`size_bytes`、`mtime_ms`、`is_directory`、`writable` |

**可直接复制的“打开文件并读入文本”片段**：
```cpp
#include "prism/app/message_bus.hpp"
#include "prism/protocols/file_chooser.hpp"
#include "prism/protocols/fs.hpp"

// 1. 头文件里声明 MessageBus 与 CallGuard 成员（CallGuard 必须存为成员，绝不可丢弃！）
prism::app::MessageBus bus_;
prism::app::CallGuard chooser_call_;
prism::app::CallGuard fs_call_;

// 2. 按钮动作里弹出系统文件选择器
void MyApp::OnClickOpen()
{
    prism::proto::file_chooser::Open req;
    req.mode = static_cast<std::uint8_t>(prism::proto::file_chooser::Mode::OpenFile);
    req.title = "Open File";
    req.parent_window = bus_.ExportParentWindow();
    req.initial_dir_token = "last";
    req.request_write = true;
    req.filters = {{"Text (*.txt, *.md)", {"*.txt", "*.md"}, {"text/plain", "text/markdown"}}};
    chooser_call_ = bus_.Send(req, std::bind_front(&MyApp::OnChooserReply, this));
}

// 3. 拿到 grant_id 后通过 proto::fs::ReadGrantedText 读取内容
void MyApp::OnChooserReply(prism::app::ServiceResult<prism::proto::file_chooser::OpenReply> res)
{
    chooser_call_.Release();
    if (!res.Ok() || !res.value.accepted || res.value.items.empty()) {
        return; // 用户取消或出错
    }
    const auto &item = res.value.items.front();
    current_grant_id_ = item.grant_id;
    current_title_ = item.display_name;
    fs_call_ = bus_.Send(prism::proto::fs::ReadGrantedText{.grant_id = item.grant_id},
                         std::bind_front(&MyApp::OnReadReply, this));
}
```
> 保存文件同理：`mode = Mode::SaveFile` + 填 `suggested_name` + `parent_window = bus_.ExportParentWindow()`，拿到 `item.grant_id` 后调用 `bus_.Send(prism::proto::fs::WriteGrantedAtomic{.grant_id = item.grant_id, .content = text}, std::bind_front(...))`；后续再次点击“保存”时只要 `current_grant_id_` 有效且 `writable == true`，直接发 `WriteGrantedAtomic` 即可，无需再弹框。

### 2.4 `prism.system`（`#include "prism/protocols/system.hpp"`，需权限 `system.info`）

命名空间：`prism::proto::system`

| 请求结构体（均无入参字段） | 回执类型及精确字段 |
| :--- | :--- |
| `GetInfo{}` | `InfoReply`：`hostname`、`kernel_release`、`architecture`、`cpu_cores`、`memory_total_kb`、`memory_available_kb`、`uptime_sec` |
| `GetTelemetry{}` | `TelemetryReply`：`cpu_temp_c`、`temp_available`、`throttled_flags`、`under_voltage_now`、`under_voltage_occurred`、`load_avg_1m`、`load_avg_5m` |
| `GetClock{}` | `ClockReply`：`wall_epoch_ms`、`monotonic_ms` |

### 2.5 `prism.apps`（`#include "prism/protocols/apps.hpp"`，需权限 `apps.read` / `apps.launch`）

命名空间：`prism::proto::apps`

| 请求结构体 | 请求字段 | 回执类型及精确字段 |
| :--- | :--- | :--- |
| `ListInstalled{}` | 无 | `ListInstalledReply`：`std::vector<InstalledApp> apps`（含 `app_id`、`name`、`version`、`has_lumen_ui`、`capabilities`） |
| `Launch` | `app_id` | `LaunchReply`：`bool queued`、`std::uint64_t launch_request_id` |

### 2.6 `prism.broker`（`#include "prism/protocols/broker.hpp"`，需权限 `broker.inspect`）

命名空间：`prism::proto::broker`

| 请求结构体 | 请求字段 | 回执类型及精确字段 |
| :--- | :--- | :--- |
| `ListServices{}` | 无 | `ListServicesReply`：`std::vector<ServiceSummary> services`（含 `service_id` 哈希、`name`、`summary`、`implemented`、`method_count`） |
| `Describe` | `service_id`（`static_cast<std::uint32_t>(svc::ServiceIdFromName("prism.xxx"))`） | `DescribeReply`：`service_id`、`name`、`summary`、`implemented`、`methods` |
| `GetAuditLog{}` | 无 | `AuditLogReply`：`std::vector<AuditEntry> entries` |

### 2.7 `prism.fonts`（`#include "prism/protocols/fonts.hpp"`，无需额外权限）

命名空间：`prism::proto::fonts`

| 请求 / 订阅结构体 | 请求字段 | 回执 / 事件类型及精确字段 |
| :--- | :--- | :--- |
| `GetDefaults{}` | 无 | `DefaultsReply`：`ui_family`、`mono_family`、`serif_family`、`fallback_families[]`、`scale`、`generation` |
| `ListFamilies{}` | 无 | `ListFamiliesReply`：`std::vector<FamilyInfo> families`（含 `family`、`weights[]`、`has_italic`、`monospace`、`cjk`）、`generation` |
| `Resolve` | `family`（如 `"sans"`/`"mono"`/`"serif"`/`"cjk"`/`"emoji"` 或字体族名）、`weight`（默认 `400`）、`slant`（`0/1/2`）、`codepoint` | `ResolveReply`：`matched_family`、`path`、`face_index`、`weight`、`slant`、`monospace`、`user_owned`（用户字体同时附带只读 FD） |
| `Refresh{}` | 无 | `RefreshReply`：`generation`、`family_count`（并广播 `fonts.changed`） |
| `SubscribeChanged{}` | 无 | 事件 `ChangedEvent`：`generation`、`ui_family`、`mono_family`、`serif_family`、`scale` |
