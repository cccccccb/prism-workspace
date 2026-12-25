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
| `GetInfo{}` | `InfoReply`：`hostname`、`kernel_release`、`architecture`、`board_model`、`cpu_cores`、`memory_total_kb`、`memory_available_kb`、`uptime_sec` |
| `GetTelemetry{}` | `TelemetryReply`：`cpu_temp_c`、`temp_available`、`temp_warn_c`、`temp_crit_c`、`temp_source`、`health_flags`、`power_health`、`thermal_health`、`under_voltage_now`、`under_voltage_occurred`、`thermal_throttled_now`、`thermal_throttled_occurred`、`battery_present`、`battery_charging`、`battery_percent`、`battery_status`、`telemetry_backend`、`load_avg_1m`、`load_avg_5m` |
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

### 2.8 `prism.dialog`（`#include "prism/protocols/dialog.hpp"`，需权限 `dialog.show`）

命名空间：`prism::proto::dialog`

| 类型 | 精确字段与取值 |
| :--- | :--- |
| `Tone` | `Neutral`（常规）、`Info`（信息）、`Warning`（警告）、`Danger`（高危） |
| `FieldKind` | `Text`（单行输入）、`Password`（密码输入）、`Checkbox`（勾选框） |
| `ActionRole` | `Secondary`（次按钮）、`Primary`（主按钮）、`Destructive`（红色危险按钮） |
| `DialogField` | `id`、`label`、`kind`、`placeholder`、`initial_value`、`required`（必填校验）、`checked` |
| `DialogAction` | `id`、`label`、`role`、`is_default`（回车触发）、`is_cancel`（Esc 触发） |
| `Show`（请求） | `parent_window`（**普通应用必填 `bus_.ExportParentWindow()`**）、`tone`、`icon`（可选）、`title`（必填）、`message`、`detail`（可选浅底详情块）、`fields`（可选表单项，最多 6 个）、`actions`（1–3 个按钮）、`dismiss_on_escape`（默认 `true`） |
| `Cancel`（请求） | `request_id` → 回执 `CancelReply { bool cancelled; }` |
| `ShowReply`（回执） | `bool dismissed`（取消/Esc 时为 `true`）、`std::string action_id`（用户点击的按钮 `id`）、`field_values`（`map<id, string>`）、`checkbox_values`（`map<id, bool>`） |

**可直接复制的“关闭前保存确认（3 按钮）”片段**：
```cpp
#include "prism/app/message_bus.hpp"
#include "prism/protocols/dialog.hpp"

// 头文件成员：prism::app::CallGuard dialog_call_;
void MyApp::AskSaveBeforeClose()
{
    using namespace prism::proto::dialog;
    Show req;
    req.parent_window = bus_.ExportParentWindow();
    req.tone = Tone::Warning;
    req.title = "Save changes to notes.md?";
    req.message = "Your changes will be lost if you close without saving.";
    req.actions = {
        {"discard", "Discard", ActionRole::Destructive, false, false},
        {"cancel", "Cancel", ActionRole::Secondary, false, true},
        {"save", "Save", ActionRole::Primary, true, false},
    };
    dialog_call_ = bus_.Send(req, std::bind_front(&MyApp::OnDialogReply, this));
}

void MyApp::OnDialogReply(prism::app::ServiceResult<prism::proto::dialog::ShowReply> res)
{
    dialog_call_.Release();
    if (!res.Ok() || res.value.dismissed || res.value.action_id == "cancel") {
        return;
    }
    if (res.value.action_id == "save") {
        SaveNow();
    } else if (res.value.action_id == "discard") {
        CloseWithoutSaving();
    }
}
```

### 2.9 `prism.notify`（`#include "prism/protocols/notify.hpp"`，需权限 `notify.send`）

命名空间：`prism::proto::notify`

| 类型 | 精确字段与取值 |
| :--- | :--- |
| `Scope` | `Window`（锚定在当前窗口底部的轻提示 Toast，**必须填 `parent_window`**）、`Desktop`（桌面右上角通知卡片栈） |
| `Tone` | `Info`（蓝色）、`Success`（绿色）、`Warning`（琥珀色）、`Error`（红色） |
| `CloseReason` | `Expired`、`Dismissed`、`ActionInvoked`、`Replaced`、`ClosedByCaller`、`ParentClosed` |
| `NotifyAction` | `id`、`label`、`is_primary`（最多 2 个按钮） |
| `Send`（请求） | `scope`、`tone`、`parent_window`（`Scope::Window` 必填 `bus_.ExportParentWindow()`）、`icon`（可选）、`title`（必填）、`message`（可选）、`timeout_ms`（默认 `4000`；`0` 表示常驻不自动消失，其中 `Warning`/`Error` 常驻桌面通知仅系统组件可用）、`actions`（最多 2 个）、`replace_key`（同 key 自动原地替换旧通知）→ 回执 `SendReply { uint64_t notification_id; }` |
| `Close`（请求） | `notification_id` → 回执 `CloseReply { bool closed; }` |
| `WatchEvents{}`（用 `bus_.Subscribe`） | 事件 `ClientEvent`：`notification_id`、`kind`（`"action"` 或 `"closed"`）、`action_id`、`close_reason` |

**可直接复制的“保存成功 Toast + 失败带按钮回调”片段**：
```cpp
#include "prism/app/message_bus.hpp"
#include "prism/protocols/notify.hpp"

// 头文件成员：
// prism::app::CallGuard notify_call_;
// prism::app::ScopedSubscription notify_events_sub_;

// 1. 初始化时订阅一次回调事件（只发不带按钮的纯提示可不订阅）
if (bus_.Available()) {
    notify_events_sub_ = bus_.Subscribe(prism::proto::notify::WatchEvents{},
                                        std::bind_front(&MyApp::OnNotifyEvent, this));
}

// 2. 保存成功：发窗口内绿色 Toast（2.5 秒自动消失，不抢焦点）
void MyApp::ShowSavedToast(std::string_view file_name)
{
    using namespace prism::proto::notify;
    Send req;
    req.scope = Scope::Window;
    req.tone = Tone::Success;
    req.parent_window = bus_.ExportParentWindow();
    req.title = "Saved " + std::string(file_name);
    req.message = "Changes written to disk.";
    req.timeout_ms = 2500;
    req.replace_key = "my_app.save";
    notify_call_ = bus_.Send(req, std::bind_front(&MyApp::OnNotifySent, this));
}

// 3. 保存失败：发带 Retry / Choose File 按钮的错误 Toast
void MyApp::ShowSaveErrorToast(std::string_view detail)
{
    using namespace prism::proto::notify;
    Send req;
    req.scope = Scope::Window;
    req.tone = Tone::Error;
    req.parent_window = bus_.ExportParentWindow();
    req.title = "Could not save file";
    req.message = std::string(detail);
    req.timeout_ms = 6000;
    req.replace_key = "my_app.save";
    req.actions = {{"choose_file", "Choose File", false}, {"retry_save", "Retry", true}};
    notify_call_ = bus_.Send(req, std::bind_front(&MyApp::OnNotifySent, this));
}

// 4. 接收按钮点击事件
void MyApp::OnNotifyEvent(prism::proto::notify::ClientEvent ev)
{
    if (ev.kind != "action") {
        return;
    }
    if (ev.action_id == "retry_save") {
        SaveNow();
    } else if (ev.action_id == "choose_file") {
        OpenSaveAsChooser();
    }
}
```

### 2.10 用 `.pidl` 声明并动态注册应用自己的后台服务（3 步上手）

如果第三方应用或扩展模块需要对外提供可被其他应用或 `prism-mcp` 发现并调用的后台服务，**不要修改 `prismd` 源码**，按以下 3 步直接接入：

1. **写 `.pidl` 协议文件**（如 `my_sync.pidl`，应用服务必须用 `domain app;` 且服务名为 `app.<你的app_id>.*`）：
```text
/// Local sync worker service for acme_notes.
service app.acme_notes.sync {
    domain app;

    struct SyncNowReply {
        synced_count: u32 = 0;
    }

    /// Trigger immediate vault synchronization.
    method SyncNow(1) {
        force: bool = false;
    } -> SyncNowReply {
        wire: "sync.now";
        cap: none;
        risk: low;
    }
}
```
2. **在 `CMakeLists.txt` 自动生成 C++ 头文件**：
```cmake
prism_generate_protocols(
    TARGET acme_sync_proto
    IDLS "${CMAKE_CURRENT_SOURCE_DIR}/my_sync.pidl"
)
target_link_libraries(my_sync_daemon PRIVATE acme_sync_proto prism_svc)
```
3. **在后台进程注册 `IServiceProviderHandler`**：
```cpp
#include "prism/protocols/my_sync_descriptor.hpp"
#include "prism/svc/service_provider.hpp"

class SyncHandler final : public prism::svc::IServiceProviderHandler {
public:
    void HandleCall(const prism::svc::ProviderCallContext &ctx) override
    {
        if (ctx.method_id != static_cast<std::uint32_t>(prism::proto::sync::Method::SyncNow)) {
            ctx.ReplyError(prism::svc::Status::NotFound, "Unknown method");
            return;
        }
        prism::proto::sync::SyncNow req;
        if (!prism::proto::DecodeDto(ctx.payload, req)) {
            ctx.ReplyError(prism::svc::Status::InvalidArgument, "Invalid payload");
            return;
        }
        ctx.ReplyDto(prism::proto::sync::SyncNowReply{3U});
    }
};

// 连接 prismd 后（进程须持有 "service.provide" 能力）：
prism::svc::ServiceClientConnection conn;
conn.Connect();
prism::svc::ServiceProviderHost host(conn);
SyncHandler handler;
host.RegisterService(prism::proto::sync::BuildRegisterServiceRequest(), &handler);
```
> 注册成功后，`prism_list_services` 会立即显示 `app.acme_notes.sync` 及完整 JSON Schema，任意客户端可用 `MessageBus::Send(prism::proto::sync::SyncNow{...}, ...)` 或 `prism_call_service` 零重编直接调用；进程退出时 `prismd` 会自动注销并清理。
