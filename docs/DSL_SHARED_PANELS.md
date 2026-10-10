# 共享系统面板的模块加载（D7c2）

日期：2026-10-10。状态：已实现并通过相关 CPU/SDK 与隔离 Wayland/V3D 门禁。

## 契约与顺序

共享反馈、确认和文件面板是 SDK 的可信前端资源。生产 Host 不读取应用提供的面板，
不从当前工作目录查找资源，不在 owner 回调中读取/解析 DSL。系统根由 HostConfig 的
可信绝对路径或安装前缀指定；来源 Provider 的创建和 canonical 校验仍在预算准入后。

每个面板显式导入 Prism.Controls、Prism.Core 和包内公共常量文件，导出 Default，声明
带默认值的 typed models。保留框架的 reserved model/action 名、原布局和主题引用；
业务模块不能覆盖这些名字。根节点和图标属性通过注册目录绑定。

复用现有 MasterLoadSession 的单 View 路径：PrepareFrontend → 来源复核 publication
→ PreparedComponent；不新建 parser 或未计量线程。所有会话共享 Host 的 TaskScheduler
和 SessionTaskBudget，默认 SmallFrontendTaskLimits。PreparedComponent 持有发布结果
租约，直至 SDK 面板模板释放。

1. Preview 的首个像素提交后，排队 Master 与反馈面板准备；无 Preview 时随 Master 排队。
2. Master 候选完成且 Preview 已实际呈现后，按原规则加载业务 DSO，但不 create/Ready。
3. 只有声明 owner task ABI 的业务才排队确认和文件面板；准备期间继续泵 Wayland/control。
4. 必需面板全部发布完成后，owner 配置模板并开始 Master 安装；Master 提交前保持业务
   回调关闭。面板缺失、解析/来源/模板校验失败明确终止启动，不能静默降级能力。
5. 关闭/失败停止面板会话，释放候选和租约。caller control FD 的优先权、实际 Master
   呈现后 deferred 调度、任务输入屏障及恢复端点保持现有规则。

本批统一 CPU 准备和安装前边界；窗口运行期的 Scene 组合仍由现有 owner 事务负责。
不会将 shared panel 的模型并入应用 Loading.Binding，也不改变业务 ABI 或版本值。
各面板分别持有经过来源复核的发布结果；本批没有增加跨三个面板的来源事务或运行期
热替换协议。系统面板资源应随 SDK 安装，不能将文件修改当作运行期主题切换。

## 验证范围

验证真实共享资源的 typed models、包内导入、发布租约、来源变化和错误诊断；验证 Host
取消/失败，以及真实 Notepad 文件任务、确认/反馈、鼠标键盘、动画恢复输入屏障。
样式和内容保持既有设计，功能门禁不代表新一轮视觉或性能测量通过。

### 验收（2026-10-10）

- WSL GCC14 ARM64 构建 **250 个 ELF**；Pi 测试期间并行复建成功，产物摘要一致。
- 面板专项 **12/12**；相关完整门禁 **80/80**，含 77 个 CPU/SDK 项及三个真实
  Wayland/GLES 门禁：Host 19 场景、owner task provider 14 场景、Notepad 4 场景。
- 三个原生门禁均使用 **V3D 4.2.14.0**，独立 WM 已回收。缺失共享面板的 Host
  在 Preview 实际呈现后失败，不提交 Master、不发送 BackendReady。
- 整轮前后 **247 文件、295,292,372 字节**摘要一致；各项只复核声明依赖。
  电源采样均为 **0x50000/current_flags=0**。
- 首两次专项发现并修正入口 role 标识符、未限定 TextField，以及三个测试读取源码
  路径的问题；最终使用部署资源验证。失败结果保留，不计入通过结论。
- `check-code-style.py` 通过（615 个生产文件、239 个测试文件，生产最长 687 行）；
  WM 符号与动态依赖审计未见客户端 Scene、ClientApplication、WaylandWindow、
  Skia renderer 或 Qt 依赖。

源码冻结指纹：efb0a783a0d87be4c6b19bc3474e7952322020f4320db2ecc3be4c108846582d。
完整报告：/home/ss/build/prism/validation/dsl-host-frontend-efb0a783a0d87be4-20261010T093819Z/REPORT.md。
文档收尾在测试结束后进行，另存非 Markdown 输入不变证明。未替换正式桌面；实体屏
视觉、动画 FPS、性能测量与异步主题切换仍需各自验收。

D7c3 作者工具/Skill 与旧 AOT 清理已完成，见[作者工具](DSL_AUTHOR_TOOLS.md)。
下一步 D8：实体屏与启动/关闭/环境变化收束。
