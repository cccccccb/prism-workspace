---
name: prism-core-dev
description: Modify or review Project Prism core engine modules (prism-wm, prism-app-host, prism_lumen, prism_svc/prismd, prism-mcp) while enforcing strict layer boundaries, C++20 coding style, typed DTO/enum contracts, external data-driven configs, and pre-release single-contract discipline. Use for platform core changes and code reviews.
---

# Prism 内核研发与代码审查手册（`prism-core-dev`）

> 面向**修改 Prism 平台本体代码或做 Code Review 的开发者 / AI**。本文只讲**分层边界、编码铁律、扩展必改文件清单与自动自审命令**，不讲底层引擎原理。

---

## 🚨 STOP：改任何内核代码前强制确认（禁止跳过、禁止违例）

1. **先判归属层，绝不跨层乱塞代码**：
   - `prism-wm`：只管窗口树、BSP 布局、焦点、装饰、跨 surface 背景效果；**严禁**加入具体应用名分支、DSL 逻辑或业务规则。
   - `prism-app-host`：只管通用 Lumen 渲染、输入、主题、资源与业务 `.so` 生命周期；**严禁**写死某个应用的专属业务。
   - `prism/lumen/`：只管 `.prism` 编译、Typed IR（`.pir`）与 `emit-cpp` 契约生成；**严禁**绑定具体后端服务。
   - `prism/svc/`（`prismd`）：只管沙箱系统服务与 Broker 鉴权；**严禁**依赖图形/Wayland 库。
   - `prism/mcp/`（`prism-mcp`）：只管 MCP 协议桥接与强类型分发；所有说明文案、工具 Schema、提示词、错误提示模板**必须外置在 `resources/mcp/`**，严禁写死在 C++ 源码里。
2. **先看“必改清单”再动手**：新增 `prismd` 服务方法、新增 `prism-mcp` 工具、新增 Lumen 属性/控件/图标前，必须打开 [扩展必改文件清单](references/extension-checklists.md)，确保契约、实现、文档与 Skill 白名单同步更新。
3. **两项强审批红线（未经用户明确同意严禁触碰）**：
   - **禁止擅自修改 `AGENTS.md`**。
   - **禁止在小功能/小改动时私自增删或改写 `tests/` 用例**（仅在用户明确允许或大版本重写时调整测试）。

---

## ❌ 高危 Code Review 直接打回黑名单（11 条铁律）

| ❌ 直接打回的违规写法 | ✅ 唯一合规写法 |
| :--- | :--- |
| 在业务逻辑里内联比较字符串：`if (op == "set_theme")`、`if (arg == "--help")` | 所有协议/命令/参数/op 字符串集中定义在独立 `*_types.hpp`/`.cpp`，边界**一次解析为 `enum class`**，业务层一律 `switch` 或查枚举表 |
| 内联拼装 JSON 字面量、字符串拼接 JSON，或用 `find`/`substr` 抠 JSON 字段 | 全部通过强类型 C++ DTO + `NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT` 在边界序列化/反序列化 |
| 把指南文案、Prompt 文本、工具描述、错误提示语写死在 C++ 字符串常量里 | 外置到 `resources/mcp/gateway.json` 与各后端 `mcp/manifest.json` / `.md`，运行时动态加载并支持免重编热更新 |
| 在异步回调、事件监听或对象成员里存留 lambda（哪怕无捕获） | 仅允许 ≤ 10 行的局部同步算法 lambda；长期/异步回调一律用**具名结构体、具名静态函数或 `std::bind_front`** |
| 使用 `goto` 或引入任何 Qt 头文件/宏/容器 | 严禁 `goto` 与 Qt；清理统一用 RAII 与提前返回 |
| 单个生产 C/C++ 文件超过 **800 物理行**（含注释与空行） | 按职责拆分为多个编译单元并加入 `CMakeLists.txt`，禁止靠删空行/压格式凑数 |
| 向客户端、Lumen 表达式或 Host/MCP 自省暴露窗口宽高（`viewport_width`/`viewport_height`/`@viewport.*`），或在 Host 主循环中执行阻塞 IPC 读写 | 窗口尺寸完全由 Wayland 合成器 BSP 布局独占计算，客户端禁止读取；Host 侧自省服务（`AppHostInspectServer`）必须采用全非阻塞 `SOCK_NONBLOCK` 状态机 + `SO_PEERCRED` 同 UID 鉴权 + 槽位/单连接截止时间上限，零阻塞 UI 渲染 |
| 未经讨论就升级 ABI / format / schema / SDK 版本号，或保留新旧双轨兼容层 | 处于 Pre-release 单一契约期：保持现有版本号，同步迁移所有生产方与消费方，不留历史兼容层 |
| 函数内部校验、准备、处理、提交、清理黏成一坨，或 `#include` 不分组 | 阶段之间用有意义的空行分隔；`#include` 按自身头 → 项目头 → 标准库分组留空行 |
| 直接手写错误字符串散落在各处 `return MakeError("...", "...")` | 构造独立的 `ErrorBuilder` 类 + 强类型 `ErrorCode` 枚举 + 外部模板渲染 |
| 改完不跑格式化、不跑双架构编译就提交 | 必须跑完下方退出门禁的全部命令，且默认**等用户复审后再 `git commit`**（除非用户已明确要求直接提交） |

---

## 必须按需查阅的详细手册

- **新增 `prismd` 方法 / `prism-mcp` 工具 / Lumen 控件的逐文件改动清单**：[references/extension-checklists.md](references/extension-checklists.md)
- **提交前自动化自审脚本与 C++ 排版/拆分细则**：[references/review-and-style-gates.md](references/review-and-style-gates.md)
- **仓库原始权威规范**：[docs/CODING_STYLE.md](../../CODING_STYLE.md)、[docs/RELEASE_POLICY.md](../../RELEASE_POLICY.md)

---

## 🏁 提交前硬性退出门禁（全部通过才可交付复审）

- [ ] 已运行 `python3 tools/check-code-style.py --format && python3 tools/check-code-style.py` 并看到 `Code style checks passed.`。
- [ ] 已运行自审脚本确认：所有改动生产文件 ≤ 800 行、`goto=0`、无长期/异步 lambda、业务逻辑无内联原始字符串比较。
- [ ] WSL x86_64 编译安装通过且现有 CTest 全绿；ARM64 交叉编译对应目标 0 错误 0 告警。
- [ ] 未未经允许改动 `AGENTS.md` 或 `tests/`；关联的规范文档与 Skill 白名单已同步更新。
