# DSL 作者工具与开发模板（D7c3）

日期：2026-10-10。状态：已实现，相关 CPU/SDK 与隔离 Wayland/V3D 门禁通过。

## 当前契约

`prism-frontend` 是离线 CPU 检查工具，使用与 Host 相同的注册目录、包元数据映射、
预算任务、模块准备、来源复核发布及组合接口。不生成另一套 AST、缓存格式或版本。

```sh
prism-frontend check-app /absolute/path/to/application-package
prism-frontend check-theme /absolute/path/to/themes glass dark
prism-frontend check-theme /absolute/path/to/themes glass light
prism-frontend check-motion /absolute/path/to/motions prism
```

- `check-app` 严格读取当前 manifest，校验模块和 assets 的包内位置，但不加载业务 DSO。
  Preview 与 Master 使用各自的来源注册；Loading 的 layout、全部 critical/deferred
  模块均准备并发布，执行 critical 组合及 deferred 模型/来源一致性验证。
- 所有应用准备使用 Host 的 SmallFrontendTaskLimits 与 TaskScheduler，会话预算为
  默认值；每个阶段继承 8 MiB DSL 图总量约束。应用任务等待上限 30 秒。
  离线检查可读取 deferred 内容，不调用 MasterPresented、不宣称实际呈现完成。
- 主题与动效检查直接使用当前 `LoadTheme/LoadMotion` 作者入口。主题检查连同所选
  动效包解析并复核来源，主题根的同级目录必须有对应 `motions/`。
- 成功输出一个 typed JSON 报告，含 scope、实现摘要与已检查入口；失败输出诊断并
  返回 1，用法错误返回 2。应用报告列出已检查入口；主题/动效报告给出种类和 ID。
  成功返回不证明业务 ABI、Scene、图片解码、GPU、输入、
  视觉、真实启动时序或性能通过。命令不安装、注册或启动应用，不修改输入文件。

`prism-resource-pack build/verify` 继续负责显式 spec 的只读资源包。`.prismres` 是模块
与资源来源，不是业务应用容器或编译 AST。应用包仍为 manifest、模块、DSL/资源目录；
模块编译与安装由应用自己的 CMake 管理。

## 删除旧路径

删除 `prism_aot_tools`、旧 `prism-compiler`、`prism-pack` 及对应安装项；删除旧 parser、
二进制 AST generator/loader、旧 package manager 及专属 scene/modifier 实现和头文件。
保留当前 DocumentParser 共用的 Lexer、source/error 值类型，及运行时纯值准备接口。
测试不再为了验证已删除格式而保留旧库：装饰/IPC 测试保留其有效运行行为，当前包
manifest 和模块前端继续覆盖严格 JSON、导入和来源边界。没有历史兼容回退。

## Skill 与 starter

仓库 `docs/skills/prism-app-ui/` 是维护源。Skill 路由到当前模块/Host、主题/动效及
共享系统面板契约；starter 使用显式 import/export、typed 模型和独立 Preview/Master。
复制模板后单独构建业务模块，再使用 `check-app` 检查实际输出包。测试另行编写，
不能把模板、测试或 probe 放进生产桌面包。WSL 必须通过 ARM64 工具链构建，目标
检查工具在 Pi 的独立验证副本执行；不使用 Pi 的旧源码、缓存或正式会话作夹具。

后续 D8：实体屏与启动/关闭/环境变化收束，之后回到材质与动画主线。

## 验收（2026-10-10）

- WSL GCC14 ARM64 构建 **250 个 ELF**；Pi 测试期间并行复建通过，产物摘要一致。
- 工具专项 **10/10**，相关完整门禁 **82/82**（79 个 CPU/SDK、3 个真实 Wayland/GLES
  门禁）。原生场景为 Host 19、owner task provider 14、Notepad 4；三个 WM 均使用
  V3D 4.2.14.0 并已回收。
- CLI 验证真实 starter 的 Preview/Master/layout/critical/deferred、未声明模型、缺失
  deferred 文件、Slot 缺失、非法导出、symlink 越界、只读包导入及损坏包拒绝；四个
  主题的明暗配色与三个动效包均通过，失败及用法错误的退出码已验证。
- 独立复制的 starter 在 WSL 交叉构建成功；ARM64 业务模块导出当前 C ABI，无图形
  依赖，九份部署资源与模板一致。此处未单独运行 Counter 的业务回调或实体屏预览。
- 新安装暂存 **81 个生产文件**，包含 prism-frontend/prism-resource-pack，无旧工具、
  tests/probes/starter。新检查工具的动态依赖不含 Wayland、EGL、Skia、wlroots 或 Qt。
- 代码规范检查通过：588 个生产文件、240 个测试文件，生产最长 687 行；Skill
  quick_validate 与本地相对链接检查通过。未增加版本或旧格式兼容回退。
- 整轮前后 **251 文件、298,570,112 字节**摘要一致；单项只检查声明依赖。电源
  均为 0x50000/current_flags=0。独立 RAM 副本完整回读并验证后清理，未替换正式桌面。

源码冻结指纹：542f2dc5f5bf25953f2462319ad2f02de54ceb16c7b249964f325d22651aaabf。
完整报告：/home/ss/build/prism/validation/dsl-host-frontend-542f2dc5f5bf2595-20261010T103849Z/REPORT.md。
文档收尾另存非 Markdown 输入不变证明；本轮不是实体屏视觉或动画 FPS/性能验收。
