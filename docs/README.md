# Prism 文档索引

## 第三方应用开发与 AI Skill 入口

新应用按 Stage 2.4 统一 Lumen（`.prism` → `.pir`）、`prism_backend_sdk`、`prismd` 与 `prism-mcp` 契约开发，按角色选用对应 Skill：

| 文档 / Skill | 用途 |
| --- | --- |
| [第三方应用设计与开发总览](THIRD_PARTY_APP_GUIDE.md) | Stage 2.4 应用架构、开发顺序、模板入口与 Skill 路由 |
| [`prism-desktop-operator` Skill](skills/prism-desktop-operator/SKILL.md) | 通过 `prism-mcp` 观测、操控、诊断与自动化验证 Prism 桌面 |
| [`prism-lumen-ui` Skill](skills/prism-lumen-ui/SKILL.md) | Lumen（`.prism`）前端语法、精确白名单、视觉尺度与可复制模板 |
| [`prism-app-backend` Skill](skills/prism-app-backend/SKILL.md) | C++20 业务模块（`.so`）、`prism_backend_sdk`、`prismd` 服务与 `PrismAppPackage.cmake` 打包 |
| [`prism-theme-motion` Skill](skills/prism-theme-motion/SKILL.md) | 主题（`theme.prism`）与动效包（`motion.prism`）精确白名单、双配色与验收 |
| [`prism-build-deploy` Skill](skills/prism-build-deploy/SKILL.md) | WSL x86_64 与 ARM64 交叉编译、无头 WayVNC 预览、WSL 产物清理与 Pi 安全边界 |
| [`prism-core-dev` Skill](skills/prism-core-dev/SKILL.md) | 平台内核分层红线、编码自审门禁与新增服务/MCP/Lumen 扩展清单 |
| [Counter 应用模板](skills/prism-app-backend/assets/starter/README.md) | 可复制的 Stage 2.4 CMake + Lumen + `SettingsClient` 完整示例 |
| [Notepad 真实应用](../prism-notepad/README.md) | 多文档文本编辑、共享文件任务、异步读写与关闭续接 |
| [通用文本编辑契约](TEXT_EDITING.md) | TextField/TextArea、typed edit 事件与窗口关闭确认 |

所有 Skill 正文统一维护在 `docs/skills/<skill-name>/`，`.agents/skills/` 软链指向同一份正文。人和 AI 共用同一套规范与现行契约。

[文字行高与控件状态配方](INTERFACE_CONTROLS_AND_TYPOGRAPHY.md)：lineHeight、共享状态 token 与独立验证样例。

## 当前契约与实现规范

| 领域 | 文档 |
| --- | --- |
| 界面系统设计与执行计划 | [INTERFACE_SYSTEM_PLAN](INTERFACE_SYSTEM_PLAN.md)（控件状态、浮层、文件任务、动效与能力差异） |
| 界面系统视觉参考 | [图01—05与连接颈C方案](design/interface-system/README.md)（用户参考稿、修订选择及实机验收边界） |
| 空间交互与顶部中枢视觉封版（V4） | [Prism Spatial UX v4 视觉基准](design/prism-spatial-v4/README.md)（顶层棱镜流光丝、AI Lens、左上角实时空间蓝图与 GPU 棱镜流光边框） |
| 桌面画布与 Workspaces 工作组缩放总览（P1-3 阶段三） | [P1_3_DESKTOP_AND_WORKSPACES_DESIGN](P1_3_DESKTOP_AND_WORKSPACES_DESIGN.md)（`prism-desktop` 动态壁纸/环境时钟/右键毛玻璃菜单/壁纸快选与 `prism-wm` `SurfaceGeometry` GPU 工作组缩放总览、底部 BSP 微缩拓扑条与全套快捷键） |
| OS 全局快捷键注册与分发子系统（`prism.shortcuts`） | [OS_GLOBAL_SHORTCUTS_DESIGN](OS_GLOBAL_SHORTCUTS_DESIGN.md)（`prismd` 统一快捷键注册仲裁/用户覆写持久化、`prism-wm` 非阻塞直连 O(1) 编译键表拦截、`CompositorLocal` 零延迟执行与 `DaemonDispatch` 精准回调路由） |
| 交互动效体系与 Lumen 声明式进出场（P1-4） | [P1_4_INTERACTION_MOTION_DESIGN](P1_4_INTERACTION_MOTION_DESIGN.md)（`motion.prism` 语义词表、WM `WlrXdgPopup` GPU 零重绘进出场投影、Lumen `enter`/`exit` 呈现过渡与时钟/空工作区动效、WM `WorkspaceTransition` 空间滑动、`Text.textMotion` 字形滚动） |
| 外壳角色、全员沙箱与可信进程策略（P1-4） | [P1_4_SECURITY_ROLE_TRUST_DESIGN](P1_4_SECURITY_ROLE_TRUST_DESIGN.md)（`prismd` `trust.d/*.json` 策略驱动鉴权、全员强制内核沙箱与 `AppTrustDomain` 解耦、WM 正交 `ShellSurfaceSpec` 与 `overlay_tree_` 取代 4 枚举 `WindowRole`） |
| Owner任务与局部模态 | [OWNER_TASK_AND_MODAL_SCOPE](OWNER_TASK_AND_MODAL_SCOPE.md)（5a C++核心、提交输入门禁与生命周期） |
| Owner任务呈现生命周期 | [OWNER_TASK_PRESENTATION_CONTRACT](OWNER_TASK_PRESENTATION_CONTRACT.md)（TaskSession、输入采用与终态退休继续有效；旧客户端退出绘制值已封存，当前窗口路径见WM surface契约） |
| Owner任务客户端开合历史（封存） | [OWNER_TASK_MOTION_CONTRACT](OWNER_TASK_MOTION_CONTRACT.md)（原任务时间轴、同buffer开合及采用记录；当前接入见[WM surface呈现](WM_SURFACE_PRESENTATION.md)） |
| 任务Provider与业务ABI | [OWNER_TASK_PROVIDER_CONTRACT](OWNER_TASK_PROVIDER_CONTRACT.md)（5b Confirmation、Host真实归属与共享DSL面板） |
| 文件任务与异步目录 | [FILE_TASK_PROVIDER_CONTRACT](FILE_TASK_PROVIDER_CONTRACT.md)（5c typed文件请求、工作线程模型、共享面板与覆盖重验） |
| 文件业务与异步关闭 | [NOTEPAD_TASK_AND_CLOSE_CONTRACT](NOTEPAD_TASK_AND_CLOSE_CONTRACT.md)（5d Notepad真实读写、保存快照、typed Close ABI与取消恢复） |
| 值控件交互契约 | [CONTROL_VALUE_CONTRACT](CONTROL_VALUE_CONTRACT.md)（值核心、Checkbox 与 Radio/Segment 已接入；Slider 待实现） |
| 代码规范 | [CODING_STYLE](CODING_STYLE.md) |
| 首次发布前开发规则 | [RELEASE_POLICY](RELEASE_POLICY.md)（单一开发契约，不增加版本号或历史兼容层） |
| 应用启动与进程边界 | [APP_LAUNCH_CONTRACT](APP_LAUNCH_CONTRACT.md)、[PROCESS_CONTRACTS](PROCESS_CONTRACTS.md) |
| 统一 Host 与业务模块 | [APP_HOST_RUNTIME](APP_HOST_RUNTIME.md) |
| Preview/Master 与并行加载 | [MASTER_PARALLEL_LOADING](MASTER_PARALLEL_LOADING.md) |
| 客户端 SDK 与 Scene | [CLIENT_APP_SDK](CLIENT_APP_SDK.md)、[CLIENT_SCENE_RUNTIME](CLIENT_SCENE_RUNTIME.md) |
| Lumen 语言与渲染反哺 Typed IR（Stage 2.1–2.3 已落地） | [Lumen 语言/包/解耦契约](LUMEN_LANGUAGE_SPEC.md)、[Typed UI IR (.pir) 契约](LUMEN_IR_CONTRACT.md) |
| 后端服务框架与 SDK（Stage 2.3.5 定稿，含 Stage 2.5 网络/音视频与 Stage 3 预留） | [后端服务框架与 SDK 规范](BACKEND_SDK_AND_SERVICE_SPEC.md)（`prism_svc`、`prismd`、SQLite WAL、`prism.broker`、零拷贝 `VideoSurface` 与 `prism_backend_sdk`） |
| MCP 协议接入与 AI 协作（`prism-mcp` v1a） | [Prism MCP 规范](PRISM_MCP_SPEC.md)（独立 C++20 stdio JSON-RPC 2.0 Server、自引导 Resources/Prompts、14 个确定性 Tools 与 Broker 鉴权） |
| DSL 与绘制契约 | [DSL_REWRITE_PLAN](DSL_REWRITE_PLAN.md)、[DISPLAY_LIST_CONTRACT](DISPLAY_LIST_CONTRACT.md) |
| 通用绘制内容复用（B1/B2与严格B3完成，Pi36/36、Notepad两模式各4/4；真实负载0hit） | [RETAINED_PAINT_DESIGN](RETAINED_PAINT_DESIGN.md)（内容/呈现分离、原生GPU隔离保留、预算/退役、独立成本与透视RasterPolicy边界） |
| 首版窗口级投影（W1–W3完成，Pi42/42、Notepad4/4、Provider14/14；实体视觉/帧成本待W4） | [WM_SURFACE_PRESENTATION](WM_SURFACE_PRESENTATION.md)（同 Host 独立 dialog surface、标准父子/模态关系、WM 最新纹理投影及 W1–W4 顺序） |
| 客户端透视/缩放光栅策略（设计保留，首版暂缓） | [PROJECTED_RASTER_POLICY](PROJECTED_RASTER_POLICY.md)（固定密度、通用运动意图、终态原生提交、质量/预算边界及原 R0–R5 顺序） |
| DSL 模块重设计（D1–D7 相关门禁通过；D8a 实体屏完成；D8b10 compose 通用动画60FPS；D8b14 通用局部投影边界A已落地，panel面积降至1/6、6job→5job；原生/GPU5/5、minimal动画2/2，full冷失败保留；owner/WM总成本仍超过60Hz预算，严格GPU复用B3已实现、真实Notepad0hit，客户端透视RasterPolicy暂缓，窗口级投影转向WM；shader cache暂缓） | [模块/资源](DSL_MODULE_SYSTEM_DESIGN.md)、[类型注册与编译](DSL_TYPE_REGISTRY_DESIGN.md)、[只读资源包与工具](DSL_RESOURCE_PACK.md)、[统一编译候选](DSL_FRONTEND_COMPILATION.md)、[来源与任务预算](DSL_FRONTEND_TASKS.md)、[注册式布局与组合](DSL_FRONTEND_COMPOSITION.md)、[包前端与 Host](DSL_PACKAGE_FRONTEND.md)、[主题/动效作者入口](DSL_AUTHOR_FRONTEND.md)、[共享系统面板](DSL_SHARED_PANELS.md)、[实施顺序](DSL_MODULE_IMPLEMENTATION_PLAN.md)、[D8 实机与成本](DSL_D8_VALIDATION.md)、[设计示例](design/dsl-modules/README.md) |
| 主题编写与切换 | [THEME_AUTHORING](THEME_AUTHORING.md)、[DSL_THEME_RUNTIME](DSL_THEME_RUNTIME.md) |
| DSL 作者工具与模板 | [DSL_AUTHOR_TOOLS](DSL_AUTHOR_TOOLS.md)（统一 CPU 检查、资源打包与 Skill/starter；删除旧 AOT 管线） |
| 材质与图片资源 | [SURFACE_MATERIALS](SURFACE_MATERIALS.md)、[IMAGE_RESOURCES](IMAGE_RESOURCES.md) |
| 渲染调度与失效传播 | [RENDER_SCHEDULING_AND_INVALIDATION](RENDER_SCHEDULING_AND_INVALIDATION.md) |
| WM 渲染启动策略 | [WM_RENDER_POLICY](WM_RENDER_POLICY.md)（集中 scanout 配置、Pi GPU 合成基线、会话参数与状态观测） |
| 多 surface GPU 所有权 | [MULTI_SURFACE_GPU_CONTRACT](MULTI_SURFACE_GPU_CONTRACT.md)（共享 Context/Ganesh、独立 WSI/损伤/提交基线；Host 自动 child 随后接入） |
| Popup surface 计划 | [POPUP_SURFACE_PLAN_CONTRACT](POPUP_SURFACE_PLAN_CONTRACT.md)（不可变导出、最终配置局部布局与功能 geometry/阴影 buffer 分离） |
| Popup 原生背景效果 | [POPUP_BACKDROP_CONTRACT](POPUP_BACKDROP_CONTRACT.md)（v3 能力、父正文采样、坐标/损伤与首次清洁正文屏障） |
| Popup 子层生命周期 | [POPUP_TARGET_LIFECYCLE](POPUP_TARGET_LIFECYCLE.md)（自动 native、可信输入、独立提交与聚合动画许可） |
| 动画运行时与 DSL 契约 | [ANIMATION_RUNTIME_SPEC](ANIMATION_RUNTIME_SPEC.md)（Paint Transition、StateRule 与装饰呈现；保留层后续实施） |
| 通用交互状态与桌面控制区 | [INTERACTION_AND_PRESENTATION_SPEC](INTERACTION_AND_PRESENTATION_SPEC.md)（固定 InteractionTarget、Visual、状态规则与 Shell 接入；成功提交输入快照、鼠标组沉浸与恢复；鼠标分隔线及窗口控制见专项计划，触屏交互延期） |
| 独立动效文件与呈现适配 | [MOTION_PRESENTATION_SPEC](MOTION_PRESENTATION_SPEC.md)（当前命名Transition、typed Motion与WM窗口/组呈现；第11节旧客户端任务适配封存）；[OWNER_TASK_GEOMETRY_CONTRACT](OWNER_TASK_GEOMETRY_CONTRACT.md)、[OWNER_TASK_PROJECTIVE_CONTRACT](OWNER_TASK_PROJECTIVE_CONTRACT.md)（旧客户端任务二维/投影设计与验证记录） |
| 动画与渲染优化假设 | [ANIMATION_RENDERING_HYPOTHESES](ANIMATION_RENDERING_HYPOTHESES.md) |
| 客户端渲染线程迁移 | [CLIENT_RENDER_THREAD_MIGRATION](CLIENT_RENDER_THREAD_MIGRATION.md) |
| Wayland 生命周期 | [WAYLAND_LIFECYCLE](WAYLAND_LIFECYCLE.md) |
| launcher 与待命池 | [LAUNCHER_WORKER_POOL](LAUNCHER_WORKER_POOL.md)、[SESSION_LAUNCH_RUNTIME](SESSION_LAUNCH_RUNTIME.md) |
| Preferences 与性能测量 | [PREFERENCES_AND_PERFORMANCE](PREFERENCES_AND_PERFORMANCE.md) |
| WM定稿后的Host性能分析 | [HOST_PERFORMANCE_BASELINE](HOST_PERFORMANCE_BASELINE.md)（线程边界、当前生产测量、候选热点与计时方案） |
| Host计时与架构判断 | [HOST_ARCHITECTURE_TIMING](HOST_ARCHITECTURE_TIMING.md)（输入确认/像素准备耦合、同步事务、重复展开及P1–P3方案） |
| Host首轮实现与Pi验证 | [HOST_IMPLEMENTATION_VALIDATION](HOST_IMPLEMENTATION_VALIDATION.md)（60/60、生产UI CPU约−33%；同步事务与GPU修复放大仍待解决） |
| Host绘制与事务细化 | [HOST_DRAW_TRANSACTION_ANALYSIS](HOST_DRAW_TRANSACTION_ANALYSIS.md)（7轮物理验证；命令数变化导致Full、age=2修复传播及单一事务改造） |
| Host事务实现与统一验证 | [HOST_TRANSACTION_IMPLEMENTATION](HOST_TRANSACTION_IMPLEMENTATION.md)（64/64、11轮物理验证；修复像素减少但总CPU回退，定位Host Replay；有界提交未完成） |
| Host Replay回退归因 | [HOST_REPLAY_ANALYSIS](HOST_REPLAY_ANALYSIS.md)（实际EGL缺stencil；14会话，外置stencil8实验CPU−7.65%，原生像素103场景通过；待实现能力选择与回退） |
| Host stencil实现与flush拆分 | [HOST_STENCIL_IMPLEMENTATION](HOST_STENCIL_IMPLEMENTATION.md)（65/65、12会话；生产CPU−7.04%；瓶颈在flush与小路径resolve，submit很小） |
| Host局部重放与共享准备 | [HOST_REPLAY_PREPARATION](HOST_REPLAY_PREPARATION.md)（67/67、12会话；发令8160→3770，生产CPU仅−1.17%；小动画帧准备与上游展开待优化） |
| Host不可变内容与快照复制优化 | [HOST_CONTENT_PREPARATION](HOST_CONTENT_PREPARATION.md)（69/69、9会话；生产CPU−6.99%、UI−7.38%；同步反馈54.6ms及整树快照仍待架构优化） |
| Host区域事务阶段细化 | [HOST_TRANSACTION_PHASES](HOST_TRANSACTION_PHASES.md)（69/69、9会话；重复Blueprint复制移除但无净提速，保留节点克隆/候选校验/同步回收为下一步重点） |
| Host候选布局复用 | [HOST_LAYOUT_REUSE](HOST_LAYOUT_REUSE.md)（69/69、9会话；生产UI CPU−4.43%、进程−2.57%；保留节点克隆与同步回收仍待架构优化） |
| Host节点描述共享 | [HOST_NODE_DESCRIPTORS](HOST_NODE_DESCRIPTORS.md)（69/69、9会话；共享不可变描述/规则，整体收益未确立，下一步完整事务架构迁移） |
| Host事务架构决策 | [HOST_TRANSACTION_ARCHITECTURE](HOST_TRANSACTION_ARCHITECTURE.md)（204行原生规模实验；确认整树事务、最终步骤预算遗漏及同步取消释放，确定generation/增量准备/结果契约重构路线） |

修改某项通用能力时，同时更新对应契约、Skill 中受影响的指南和相关示例，避免应用
作者依赖过期属性或测试结论。

## 构建、部署与实机验证

| 文档 | 用途 |
| --- | --- |
| [WSL_ARM64](WSL_ARM64.md)、[WSL 产物清理](WSL_ARTIFACT_CLEANUP.md) | GCC14 ARM64 交叉开发、Pi 验证边界与每步前的归档清理 |
| [PI_BUILD](PI_BUILD.md) | Pi 编译与依赖 |
| [SKIA_BACKEND_PI](SKIA_BACKEND_PI.md)、[SKIA_GLES_PI](SKIA_GLES_PI.md) | Skia 后端与图形环境 |
| [PI_DEB_DEPLOYMENT](PI_DEB_DEPLOYMENT.md) | deb、服务、实机版本与验证记录 |
| [PI_REMOTE_DESKTOP](PI_REMOTE_DESKTOP.md) | Headless Prism、WayVNC、Windows SSH 隧道与远程输入验收 |
| [BASELINE_ACCEPTANCE](BASELINE_ACCEPTANCE.md)、[基线校验文件](baseline.sha256) | 基线验收 |

## 设计来源与阶段计划

以下文档记录设计背景和演进路径。其中的目标与计划不能单独证明某项 API 已实现；
判断当前支持情况时，以现行契约、schema 和源码为依据。

- [原始架构详细设计](Wayland_DSL_Skia_Rendering_Engine_Architecture_Detailed.md)
- [总体设计](DESIGN_SPEC.md)
- [Skia 迁移计划](SKIA_MIGRATION_PLAN.md)
- [应用迁移](APPLICATION_MIGRATION.md)
- [启动架构修订与执行计划](LAUNCH_RUNTIME_RESTORATION_PLAN.md)
- [视觉与 BSP 细化计划](VISUAL_TILING_REFINEMENT_PLAN.md)
- [WM 权威布局、组沉浸与分隔线控制实施计划](LAYOUT_CONTROL_IMPLEMENTATION_PLAN.md)（权威快照、连续手势、typed 控制会话及鼠标组沉浸/恢复；鼠标分隔线调节与递归尺寸约束、窗口图标面板和单窗全屏/父容器方向切换，触屏交互延期）
- [阶段报告](MILESTONE_REPORT.md)

- [Demo 紧凑布局修订](DEMO_LAYOUT_ADAPTATION.md)：BSP 尺寸预算、页面与真实状态绑定。

- [Concept B 已确认视觉基准](design/prism-concept-b/README.md)
- [DSL 视口条件显示](DSL_VIEWPORT_CONDITIONS.md)

纵向内容视口、裁剪、嵌套滚轮与焦点显露参见 [ScrollView 契约](SCROLL_VIEW_CONTRACT.md)。

[Popup/Menu 定位与生命周期契约](POPUP_MENU_CONTRACT.md)：同窗口浮层、主题轮廓与
4i 标准 xdg_popup 传输基础；Host 多 surface GPU/输入导出仍按阶段接入。
4j 的 GPU 资源基础见[多 surface GPU 契约](MULTI_SURFACE_GPU_CONTRACT.md)。

[圆角轮廓一致性](ROUNDED_REGION_CONTRACT.md)：逻辑命中、输入栅格、抗锯齿与 v1 模糊边界。

[通用轮廓契约](SURFACE_CONTOUR_CONTRACT.md)：有界多边形、曲线准备、参数化面板配方、payload 和
Skia 绘制/裁剪、Wayland v2 与 WM 遮罩，以及 Scene/DSL 局部路径、快照命中与输入交集。

- [Owner轻量反馈（6a）](OWNER_FEEDBACK_CONTRACT.md)：有类型请求、非模态输入、可见时间期限与文件恢复边界。

- [只读Tooltip（6b1）](TOOLTIP_CONTRACT.md)：唯一锚点、悬停/键盘说明、采用与一次截止。
- [会话确认边界（6b1）](SESSION_CONFIRMATION_CONTRACT.md)：受信入口、双回执关联与Unavailable阶段。
