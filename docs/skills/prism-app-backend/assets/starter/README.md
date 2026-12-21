# Prism Counter Starter（Lumen + `prism_app_ipc` / `MessageBus`）

最小可编译的 Prism 应用模板，演示：
- `app.prism` + `preview.prism` + `ui/presets.prism` 模块化 Lumen 前端；
- `prism_add_lumen_app(...)` 自动生成 `app.pir` 与强类型 `counter_contract.hpp`；
- `Contract::Writer` + `StateBatchGuard` 批量更新 UI；
- `MessageBus` + `prism/protocols/settings.hpp` + `CallGuard` 异步读写沙箱持久化配置（具名回调，无长 lambda）；
- `PRISM_REGISTER_MODULE(...)` 零样板 C ABI 导出。

## 使用方法

1. 复制整个 `starter/` 目录为新应用目录（例如 `apps/my_counter`）。
2. 按需修改 `manifest.json` 中的 `app_id`/`name`/`capabilities` 与 `CMakeLists.txt` 中的 `APP_ID`/`CONTRACT_NAMESPACE`。
3. 校验 Lumen UI：
   ```bash
   prismc compile app.prism -o /tmp/counter.pir
   prismc emit-cpp app.prism -o /tmp/counter_contract.hpp --namespace prism::counter_starter
   ```
4. 将目录接入主工程或安装 SDK 后的 `CMakeLists.txt`（通过 `add_subdirectory(...)`），构建并安装到 `share/prism/apps/<APP_ID>/`。
