---
name: prism-app-backend
description: Implement C++20 business modules (.so), integrate prism_app_ipc (MessageBus + prism/protocols/*.hpp) and prismd sandboxed services (Settings, Fs, FileChooser, Dialog, Notify, Fonts, System, Apps, Broker), declare capabilities in manifest.json, and package Lumen apps with PrismAppPackage.cmake. Use for Prism app backend logic, ABI integration, and packaging.
---

# Prism 应用业务模块与后端开发手册（`prism-app-backend`）

> 面向**从未写过 Prism 后端的小白 / AI**。本文只讲**怎么写对代码、怎么接服务、怎么配清单和打包、怎么验过**，不讲 Host/UDS 引擎内部实现原理。

---

## 🚨 STOP：写第一行 C++ 之前强制执行（禁止跳过、禁止凭经验瞎猜）

1. **先看生成的契约头文件，禁止盲猜 Setter/枚举名**：
   必须先确保 `app.prism` 通过 `prismc compile`，并运行一次 `prismc emit-cpp app.prism -o /tmp/check_contract.hpp --namespace <你的命名空间>`，核对清楚生成的 `LocalAction::*`、`writer_.Set*` 与 `Contract::Decoder::ReadArg` 签名，再写 C++ 业务代码。
2. **用任何后端服务前，先查精确协议结构体与 DTO 字段表**：
   应用侧统一使用 `prism::app::MessageBus`（`#include "prism/app/message_bus.hpp"`）+ 按需引入对应服务协议头（`#include "prism/protocols/<service>.hpp"`）。发消息前必须打开 [契约映射与精确 DTO 速查手册](references/dto-and-contract-cookbook.md)，**禁止凭直觉猜请求/回执结构体成员名**。
3. **直接从可编译 Starter 起步**：优先复制 [assets/starter/](assets/starter/README.md) 改写，绝不要手写 `extern "C" PrismAppModuleV1` 样板代码。

---

## ❌ 高危致命坑黑名单（AI 最常犯的 12 个错，踩中必挂）

| ❌ 绝对禁止（致命错误 / 自作聪明） | ✅ 唯一正确做法 |
| :--- | :--- |
| 丢弃 `CallGuard` 返回值：`bus_.Send(req, recv);` | **必须存为类成员变量**：`load_call_ = bus_.Send(prism::proto::settings::Get{.key = key}, LoadReceiver{this});`。临时 `CallGuard` 析构会**当场取消请求**，回调永远不会来！ |
| 忘记实现 `OnServiceReply` / `OnServiceEvent` | 只要用了 `MessageBus`，业务类**必须**写这两个成员函数并转发给 `bus_.OnServiceReply(r)` / `bus_.OnServiceEvent(e)`，否则所有异步回调石沉大海！ |
| 异步回调里写 lambda：`[this](auto res) { ... }` | 必须使用短小**具名结构体**（`struct LoadReceiver { Self *self; void operator()(...) const; };`）或 `std::bind_front(&Self::OnXxx, this)`，遵守仓库代码规范且避免悬空捕获 |
| 直接手拆 `args[0].as.number` 不检查长度与类型 | 必须先检查 `args.size()`，再用生成的 **`Contract::Decoder::ReadArg(args[0], out)`** 安全解包 |
| 连续调多个 `writer_.SetXxx(...)` 不加 `Batch()` | 每次 `Publish()` 顶部**必须**加 `const auto batch = writer_.Batch();` 合并单帧原子提交 |
| 读配置错写成 `res.value.value_json` | `prism::proto::settings::GetReply` 的真实路径是 **`res.value.entry.value_json`**（且先判 `res.Ok() && res.value.found`） |
| 手写 `extern "C"` C ABI 结构体和虚表 | `module.cpp` 固定 5 行：引入头 + `#include "prism/app/module_adapter.hpp"` + **`PRISM_REGISTER_MODULE(ns::Class, ns::Contract)`** |
| 在业务 `.so` 里直接用 `std::ifstream` / `open()` 读写 `/home`、`/tmp`、`/proc`、`/sys` 或读 `HOME`/`PRISMSOCK` 环境变量 | **运行期全部会被直接拦截失败！** 应用只能读自己包内的 `assets/`；存配置发 `proto::settings::*`，存文件发 `proto::fs::*`，查 CPU/内存/温度发 `proto::system::*`，不要碰宿主机路径 |
| 在普通应用的 `manifest.json` 里漏写 `"sandbox": "app"` 或偷偷写 `"sandbox": "system"` | 普通应用固定写 **`"sandbox": "app"`**（偷写 `"system"` 也会被启动器忽略并按 `"app"` 运行） |
| 用了服务但漏写 `manifest.json` 的 `capabilities` | 必须逐项补齐用到的最小权限（`settings.read`/`settings.write`/`fs.read`/`fs.write`/`file_chooser.use`/`dialog.show`/`notify.send`/`system.info`/`apps.read`/`apps.launch`/`service.provide`），否则运行全报 `PermissionDenied` |
| 让用户打开/保存文件、弹确认框或发提示时自己画弹窗或漏填 `parent_window` | 打开/保存文件发 `proto::file_chooser::Open`（加 `file_chooser.use`）；确认/输入表单弹窗发 `proto::dialog::Show`（加 `dialog.show`）；窗口内 Toast/桌面通知发 `proto::notify::Send`（加 `notify.send`）。凡绑定当前窗口的调用都**必须填 `req.parent_window = bus_.ExportParentWindow();`** |
| 用字符串 `if (action == "...")` 分发动作，或把 `state` 起名叫 `count` | 统一用 `static constexpr std::array<std::pair<LocalAction, ActionHandler>, N>` 按枚举分发；`app.prism` 中禁止将字段命名为 `count`（与 `LocalSlot::Count` 冲突） |

---

## 小白从零写后端模块的 6 步操作法

1. **复制 Starter 目录**：以 [assets/starter/](assets/starter/README.md) 为起点，改名 `manifest.json` 中的 `app_id`/`name`/`module` 和 `CMakeLists.txt` 中的 `TARGET`/`APP_ID`/`MODULE_NAME`/`CONTRACT_NAMESPACE`。
2. **生成并查看契约头文件**：
   ```bash
   prismc compile app.prism -o /tmp/app.pir
   prismc emit-cpp app.prism -o /tmp/my_contract.hpp --namespace prism::my_app
   ```
   打开 `/tmp/my_contract.hpp` 确认每一个 `LocalAction::*` 与 `writer_.Set*` 精确名字。
3. **写业务类 5 件套**（参考 [starter/counter.hpp](assets/starter/counter.hpp) 与 [starter/counter.cpp](assets/starter/counter.cpp)）：
   - 成员：`Contract::Writer writer_;`、`prism::app::MessageBus bus_;`、每个在途异步请求对应的 `prism::app::CallGuard` / `ScopedSubscription` 成员（按需 `#include "prism/protocols/<service>.hpp"`，无需额外服务客户端成员）。
   - 构造：先 `Publish()` 发布初始状态；再判断 `if (bus_.Available())` 通过 `bus_.Send(...)` 发起首个异步加载（**不要在构造里阻塞等 I/O**）。
   - 动作分发：`OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)` 查静态 `LocalAction` 分发表，参数用 `Contract::Decoder::ReadArg(...)` 读取。
   - 服务转发：`OnServiceReply` 与 `OnServiceEvent` 转发给 `bus_`；回调使用具名 `struct XxxReceiver` 或 `std::bind_front`。
   - 批量发布：`Publish()` 开头写 `const auto batch = writer_.Batch();` 后集中调用 `writer_.Set*(...)`。
4. **写 5 行 `module.cpp`**：只放 `PRISM_REGISTER_MODULE(prism::my_app::MyClass, prism::my_app::Contract)`。
5. **核对 `manifest.json` 与 `CMakeLists.txt`**：
   - `manifest.json`：`format_version: 1`、`runtime_abi: 1`、`ui.entry`、`ui.ir_cache: "app.pir"`、`module: "<MODULE_NAME>.so"`、最小 `capabilities`、**`"sandbox": "app"`**、`window`。
   - **沙箱期需求速查（直接对号入座，不要直接读宿主机文件）**：
     - 读自己包内的图片/JSON 数据 → 从构造函数 `assets_root` 读取即可（唯一允许直接读的目录）。
     - 存/读用户设置 → `#include "prism/protocols/settings.hpp"`，发 `proto::settings::Get` / `Set` / `Remove` / `ListPrefix`（键名必须以 `app.<你的app_id>.` 开头）+ 权限 `settings.read`/`settings.write`。
     - 存/读应用沙箱文件 → `#include "prism/protocols/fs.hpp"`，发 `proto::fs::ReadText` / `WriteAtomic` / `Stat` / `ListDir` / `OpenFd`（传相对路径，如 `"notes/a.txt"`，不要写 `/` 开头或 `..`）+ 权限 `fs.read`/`fs.write`。
     - 让用户选择宿主机文件/目录打开或保存 → `#include "prism/protocols/file_chooser.hpp"` + `fs.hpp`，填 `req.parent_window = bus_.ExportParentWindow();` 后发 `proto::file_chooser::Open` 拿到 `grant_id`，再发 `proto::fs::ReadGrantedText` / `WriteGrantedAtomic` / `OpenGrantedFd` / `ListGrantedDir` 读写 + 权限 `file_chooser.use`、`fs.read`（保存加 `fs.write`）。
     - 弹模态确认框 / 危险操作确认 / 表单输入框 → `#include "prism/protocols/dialog.hpp"`，填 `req.parent_window = bus_.ExportParentWindow();` 后发 `proto::dialog::Show` 拿到用户点的 `action_id` 与输入值 + 权限 `dialog.show`（枚举字段直接赋 `Tone::Warning` / `ActionRole::Primary`，无需强转）。
     - 发窗口底部 Toast 提示或右上角桌面通知 → `#include "prism/protocols/notify.hpp"`，发 `proto::notify::Send`（窗口 Toast 填 `scope = Scope::Window` 和 `parent_window = bus_.ExportParentWindow()`；需要接收按钮点击回调再订阅 `proto::notify::WatchEvents{}`）+ 权限 `notify.send`。
     - 读 CPU、内存、温度、主机名 → `#include "prism/protocols/system.hpp"`，发 `proto::system::GetInfo` / `GetTelemetry` / `GetClock` + 权限 `system.info`。
     - 查已装应用 / 拉起其他应用 → `#include "prism/protocols/apps.hpp"`，发 `proto::apps::ListInstalled` / `Launch` + 权限 `apps.read`/`apps.launch`。
     - 查系统默认字体 / 已安装字体族 / 刷新字体目录 → `#include "prism/protocols/fonts.hpp"`，发 `proto::fonts::GetDefaults` / `ListFamilies` / `Resolve` / `Refresh`，或订阅 `proto::fonts::SubscribeChanged`（无需额外 `capabilities`）。
     - 应用对外发布自己的动态后台服务 → 编写 `.pidl` 声明（`service app.<你的app_id>.<服务名> { domain app; ... }`）+ CMake 调 `prism_generate_protocols(...)` + 独立后台进程用 `prism::svc::ServiceProviderHost` 注册上线 + 权限 `service.provide`（详见 [速查手册第 2.10 节](references/dto-and-contract-cookbook.md)）。
   - `CMakeLists.txt`：调用 `prism_add_lumen_app(...)`，把全部 `ui/*.prism` 列进 `UI_FILES`，全部静态图片列进 `ASSETS`。
6. **跑规范与编译双门禁**：先格式化并检查代码风格，再在 WSL 本机（及 ARM64 交叉编译）编过 0 错 0 告警。

---

## 必须按需查阅的详细手册

- **`app.prism` → C++ 契约映射规则 + 全部服务精确 DTO 字段与可复制代码片段**：[references/dto-and-contract-cookbook.md](references/dto-and-contract-cookbook.md)（写业务代码前**必读**）
- **`ModuleAdapter` 全部可选钩子、`manifest.json` 能力表与 `prism_add_lumen_app` 打包参数**：[references/backend-sdk-and-abi.md](references/backend-sdk-and-abi.md)
- **可直接复制编译的完整 Starter**：[assets/starter/README.md](assets/starter/README.md)

---

## 🏁 交付退出门禁（未全部通过严禁回复“已完成”）

- [ ] `prismc compile app.prism` 与 `prismc emit-cpp app.prism` 均 0 错误。
- [ ] C++ 业务模块编译通过且 **0 告警**；所有单文件 ≤ 800 行，无 `goto`，无长生命周期异步 lambda。
- [ ] 所有异步 `MessageBus::Send` / `Subscribe` 返回值都保存在类成员 `CallGuard` / `ScopedSubscription` 中，且已实现 `OnServiceReply` / `OnServiceEvent` 转发给 `bus_`。
- [ ] `manifest.json` 为合法 JSON，已显式填写 `"sandbox": "app"`，且 `capabilities` 只包含实际使用的最小权限集。
- [ ] 业务代码里没有直接打开 `/home`、`/tmp`、`/proc`、`/sys` 或读取 `HOME`/`PRISMSOCK`，所有外部读写均通过 `MessageBus` + `prism/protocols/*.hpp` 异步消息完成。
- [ ] 已执行 `python3 tools/check-code-style.py --format && python3 tools/check-code-style.py` 并看到 `Code style checks passed.`。
