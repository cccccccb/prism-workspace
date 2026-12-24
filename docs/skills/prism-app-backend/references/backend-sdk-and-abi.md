# `ModuleAdapter` 钩子、`manifest.json` 与 `PrismAppPackage.cmake` 打包参考

> 配套技能：`prism-app-backend`。DTO 字段与契约映射见 [dto-and-contract-cookbook.md](dto-and-contract-cookbook.md)。

---

## 1. `ModuleAdapter` 自动探测的可选成员方法

用 `PRISM_REGISTER_MODULE(MyClass, my_ns::Contract)` 导出模块时，只需按需在 `MyClass` 中定义下列成员函数（**函数名和参数签名必须完全一致**，未用到的直接不写）：

| 精确成员签名 | 什么时候需要写 |
| :--- | :--- |
| `explicit MyClass(const PrismHostApiV1 *host)` | 普通应用（不需要读静态文件目录） |
| `MyClass(const PrismHostApiV1 *host, std::string_view assets_root)` | 需要读取包内 `assets/` 下数据文件（如 JSON 目录） |
| `void OnTypedAction(std::uint32_t action_id, std::span<const PrismValueV1> args)` | **几乎所有应用必填**：接收 `app.prism` 中的 `actions` |
| `void OnServiceReply(const PrismServiceReplyV1 &reply)` | **使用 `MessageBus` 时必填**：内部直接写 `bus_.OnServiceReply(reply);` |
| `void OnServiceEvent(const PrismServiceEventV1 &event)` | **使用 `MessageBus` 时必填**：内部直接写 `bus_.OnServiceEvent(event);` |
| `void Tick(std::uint64_t now_ns)` | 需要一次性定时器回调时（每次按需重新调度，禁止高频空转） |
| `void Complete(const PrismWorkCompletionV1 &c)` | 提交了 Host 后台工作线程任务时 |
| `std::int32_t RequestClose(const PrismCloseRequestV1 &r)` | 关闭窗口前需要拦截未保存草稿时 |
| `void ThemeEvent(const PrismThemeEventV1 &e)` | 需要响应全局主题/明暗变化时 |
| `void Recover()` | 异常兜底恢复状态时 |

---

## 2. `manifest.json` 完整字段与权限清单

```json
{
  "format_version": 1,
  "runtime_abi": 1,
  "app_id": "counter_starter",
  "name": "Counter Starter",
  "version": "0.1.0",
  "ui": {
    "entry": "app.prism",
    "preview": "preview.prism",
    "ir_cache": "app.pir"
  },
  "module": "counter_starter.so",
  "assets": "assets",
  "capabilities": [
    "settings.read",
    "settings.write"
  ],
  "window": {
    "width": 420,
    "height": 280
  }
}
```

### 全员强制内核沙箱与信任域
- **无需配置 `sandbox` 字段**：全部受管应用（包括 `prism_topbar`、`prism_dock`、`prism_desktop` 等系统外壳与所有三方应用）均无条件在完整内核沙箱中运行，只能直接读自己包内的 `assets/`，一切配置/文件/系统信息必须走 `capabilities` 服务接口。
- **信任域与权限隔离**：权限边界完全由包安装路径派生的 `AppTrustDomain`（系统包目录 vs 用户包目录）与最小 `capabilities` 集合决定；用户包中声明的系统特权能力或 `"shell"` 外壳表面声明均会被启动器直接拦截。

### `capabilities` 精确白名单（按最小权限原则勾选）
- `"settings.read"` / `"settings.write"`：读写 `app.<app_id>.*` 沙箱配置
- `"fs.read"` / `"fs.write"`：读写应用沙箱目录内文件，以及读写 `prism.file_chooser` 授权的 `grant_id` 文件
- `"file_chooser.use"`：调用系统文件选择对话框（`prism/protocols/file_chooser.hpp`，打开文件/多选/保存/选目录）
- `"dialog.show"`：调用绑定当前窗口的系统模态对话框（`prism/protocols/dialog.hpp`，确认/警示/输入表单弹窗）
- `"notify.send"`：发送窗口底部 Toast 与桌面通知卡片（`prism/protocols/notify.hpp`）
- `"system.info"`：查询主机信息、时钟与温控遥测
- `"apps.read"` / `"apps.launch"`：列出已安装应用 / 请求启动应用
- `"service.provide"`：允许应用后台进程向 `prismd` 动态注册自己命名空间下的服务（`app.<app_id>.*`）
- `"broker.inspect"`：自省 `prismd` 已注册服务与方法
- `"system.settings.write"` / `"dialog.system"` / `"notify.system"` / `"fs.grant.mint"` / `"service.register_system"`：系统特权项，普通应用**禁止申请**

> ⚠️ 核对一致性：`manifest.json` 里的 `app_id` 必须与 `CMakeLists.txt` 的 `APP_ID` 一致；`module` 字段 `"<name>.so"` 必须与 `MODULE_NAME` 一致！

---

## 3. `CMakeLists.txt` 打包宏完整参数

```cmake
prism_add_lumen_app(
    TARGET my_app_module                # CMake 目标名（仓库内唯一）
    APP_ID my_app                       # 应用 ID，必须与 manifest.json 的 app_id 一致
    MODULE_NAME my_app                  # 输出 my_app.so，必须与 manifest.json 的 module 一致
    ENTRY_PRISM app.prism               # 主 Lumen 入口文件
    PREVIEW_PRISM preview.prism         # 可选：快启占位文件
    CONTRACT_NAMESPACE prism::my_app    # 生成 C++ 契约的命名空间
    CONTRACT_HEADER my_app_contract.hpp # 生成的头文件名（直接 #include "my_app_contract.hpp"）
    SOURCES
        module.cpp
        my_app.cpp
    LIBS
        # 可选：额外依赖库（prism_contracts 与 prism_app_ipc 已自动链接，零 prismd 服务端依赖）
    UI_FILES
        ui/presets.prism                # 所有被 app.prism use 引入的子文件必须全部列出
    ASSETS
        assets/icon.png                 # 所有静态资源文件（若存在 assets/ 目录安装时会自动打包）
)
```

### 编译与交叉编译要点
- **本机 WSL x86_64 编译**：自动调用同构建树产出的 `prismc`。
- **ARM64 交叉编译（Pi 4B）**：CMake 配置必须传入 `-DPRISM_HOST_PRISMC=/path/to/host/bin/prismc`，构建产物会自动生成 `app.pir`、`<CONTRACT_HEADER>`、`<MODULE_NAME>.so` 并安装到 `share/prism/apps/<APP_ID>/`。
