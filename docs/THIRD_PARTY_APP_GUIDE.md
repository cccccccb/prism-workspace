# Prism 第三方应用设计与开发总览

> 基于 Stage 2.4 统一架构（Lumen `.prism` → `.pir` + `prism_backend_sdk` + `prismd` + `prism-mcp`）。遵循 [RELEASE_POLICY.md](RELEASE_POLICY.md) 单一开发契约原则。

## 1. 架构总览

第三方应用交付 **Lumen 前端（`.prism`/`.pir`）、静态资源（`assets/`）与纯 C++20 业务模块（`.so`）**。统一 `prism-app-host` 接管前端渲染与生命周期，`prismd` 提供沙箱化系统服务，`prism-launcher` 负责启动与主题调度。

```text
应用包：manifest.json + app.prism / app.pir + assets/ + <module>.so
                               ↓
                    prism-launcher → prism-app-host
                      ↙                      ↘
      Lumen Runtime → Skia (GLES)        prism_backend_sdk → prismd (UDS)
                      ↓
               Wayland surface → prism-wm (BSP / Focus / Decoration)
```

- **视图与后端彻底解耦**：`.prism` 声明 `state`、`actions`、`regions`/`layout`、`a11y.*`，由 `prismc emit-cpp` 生成强类型 C++ `Contract::Writer` 与 `LocalAction` 枚举。
- **业务模块零图形依赖**：业务 `.so` 通过 `PRISM_REGISTER_MODULE` 导出标准 C ABI，不持有 Wayland/EGL/Skia/Qt 或主循环，通过 `prism_backend_sdk` 异步访问 `prismd` 沙箱服务。

## 2. 按职责选用 AI Skill

所有 Skill 正文统一在 `docs/skills/` 维护，`.agents/skills/` 以软链接指向同一份正文：

| Skill | 适用场景 | 入口 |
| :--- | :--- | :--- |
| **`prism-lumen-ui`** | 编写/重构 `.prism` 前端、Preset、语义主题、BSP 窄窗布局与静态校验 | [SKILL.md](skills/prism-lumen-ui/SKILL.md) |
| **`prism-app-backend`** | 编写 C++20 `.so` 业务模块、接入 `prism_backend_sdk`/`prismd`、配置 `manifest.json` 与 `PrismAppPackage.cmake` | [SKILL.md](skills/prism-app-backend/SKILL.md) |
| **`prism-desktop-operator`** | 通过 `prism-mcp` 观测、操控、诊断与自动化验证运行中的 Prism 桌面 | [SKILL.md](skills/prism-desktop-operator/SKILL.md) |

## 3. 推荐开发顺序

1. **定义界面与契约（`$prism-lumen-ui`）**：梳理 `state`、`actions`、窄窗策略与主题 token，编写 `app.prism` / `ui/presets.prism` / `preview.prism`，通过 `prismc compile` 或 `prism_lumen_validate` 校验 0 错误。
2. **实现业务模块（`$prism-app-backend`）**：编写 `manifest.json`（声明最小 `capabilities`）与 `CMakeLists.txt`（调用 `prism_add_lumen_app`），实现 `Contract::Writer` + `ServiceClient` + 具名回调并通过 `PRISM_REGISTER_MODULE` 导出。
3. **联调与验收（`$prism-desktop-operator`）**：编译安装到 `share/prism/apps/<app_id>/`，通过 `prism-mcp` 启动验证 `FirstPresented`/`Activated` 里程碑、布局与配置持久化。

## 4. 可复制模板与生产参考

- **最小完整 Starter**：[Counter Starter](skills/prism-app-backend/assets/starter/README.md)（含 Lumen 前端、`SettingsClient` 沙箱持久化与 `prism_add_lumen_app` 构建脚本）。
- **Lumen 界面模板库**：[presets.prism](skills/prism-lumen-ui/assets/templates/presets.prism)、[status_card.prism](skills/prism-lumen-ui/assets/templates/status_card.prism)、[media_slider.prism](skills/prism-lumen-ui/assets/templates/media_slider.prism)。
- **真实生产应用**：[prism-notepad](../prism-notepad/README.md)、[demos/demo_settings](../demos/demo_settings/app.prism)、[demos/demo_player](../demos/demo_player/app.prism)。

完整项目规范索引见 [docs/README.md](README.md)。
