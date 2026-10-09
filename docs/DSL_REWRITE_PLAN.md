# DSL 到 DisplayList 的重写顺序

本计划落实[总体架构文档](Wayland_DSL_Skia_Rendering_Engine_Architecture_Detailed.md)中的 AST → Scene → Render Tree → DisplayList 边界。迁移分支每段保留可运行的客户端链路；发布时只保留新 SDK 与 Skia 生产 UI 路径。

1. **通用语法与语义规范。** Parser 只产出带源码位置的调用、具名/位置参数、列表、修饰符、绑定和值；不认识组件名。语义层的组件 schema 声明属性类型、默认值、子节点规则、dirty 影响及组件展开。验收：未知组件/属性、重复参数、类型错误和非法值给出位置明确的错误；现有客户端样例含义不变。旧二进制包 parser 在应用切换前暂留旧路径，不作为新 SDK 的第二套解析器。
2. **带类型的 Blueprint 与属性存储。** 语义层将语法 AST 编译为基础视觉节点和带类型的属性，保留绑定表达式；运行期属性更新按 metadata 标记 Style、Layout、Text、Paint、Composite，避免 `SetSlot` 针对某个控件硬编码。验收：普通属性或组件可在语义层加入，无须改语法 parser 或 Skia。
3. **拆分 Scene、布局和 Render Tree。** Scene 保留稳定 NodeId、状态与事件；独立布局模块计算几何，RenderTreeBuilder 从 Scene snapshot 生成视觉树并复用未变节点。DisplayListBuilder 单独从 Render Tree 生成命令。验收：Scene 不直接写 `DrawCommand`，静止页面无提交，布局与命中结果保持一致。
4. **收紧绘制契约与资源解析。** DisplayList 明确颜色/坐标/裁剪/资源语义；Skia 回放器只认识命令和资源表，删除固定字体 ID 等假设。CPU 与 GLES 对同一列表得到一致的结构和可接受像素差异。验证代码仅在 `tests/`。
5. **应用迁移与旧路径切换。** 先普通 demo，再具备授权 shell 角色的 desktop、topbar、dock；补齐它们实际需要的属性和效果。最后一次性移除旧 WM 应用渲染、旧 `prism_sdk` UI 路径与 ImGui 链接，验证生产产物只有新路径。

每段只增加当前样例需要的语义，先保证分层和错误处理正确，再根据 Pi 真机测量决定缓存、增量布局与渲染线程优化。

## 第一段当前结果

新客户端现使用 `dsl_syntax` 解析通用调用、具名/位置参数、字符串、数字、布尔、颜色、绑定、列表及修饰符，语法树不保存组件枚举。`dsl_schema` 声明目前已支持的组件、属性类型、允许范围及 dirty 影响；`dsl_frontend` 只做语义编译和 Blueprint 构造。新目标不再编译旧 `parser.cpp`，其保留仅为旧生产路径服务。非法字符、颜色、未知组件/属性、重复属性、错误类型和不允许的子节点均明确报错并附行号。

此阶段的 metadata 已建立，但运行期属性存储和 dirty 传播仍沿用现有 Scene；第二段才把这些规则真正用于状态更新。`Button` 的视觉展开目前仍在语义编译器中，第三段会进入组件构造/Render Tree。旧二进制包格式不属于新语法树，应用切换前暂不修改。

兼容检查发现容器默认 `spacing=8` 曾隐含在旧 parser 中，现已明确放进组件 schema。Pi 上 CPU 与 GLES 配置均完整构建、CTest 12/12 通过；新 parser 驱动的 headless V3D 客户端探针通过，报告 `frame=2 presented=3 images=1/1`。

## 第二段当前结果

Blueprint 现在携带 `PropertyAssignment` 与 `PropertyBinding`，每个赋值是明确的 `DslProperty` 和带类型的 `PropertyValue`；`$slot` 在语义编译时记录依赖目标，不再仅保存在 Text 节点的字符串字段中。组件默认值在 schema 中展开，Button 的文字属性转移给其文字子节点。

Scene 持有每个节点的属性存储与绑定索引，`SetProperty`、`SetBinding` 是统一更新入口；`SetSlot` 和 `SetBackground` 仅保留便捷调用。schema 同时声明 DSL 输入类型、运行期类型、数值范围及 dirty 影响。例如颜色变化只标记 Paint，文字和字号变化标记 Layout/Paint，动作字符串变化不要求重绘。错误类型、非法数值、相同值不会改变 Scene。现有 Style、文字和图片字段是属性存储派生的布局/绘制缓存。

这一步仍以整棵 Scene 重新布局或生成 DisplayList，尚未做节点级 dirty 传播、布局边界或 Render Tree；这些属于第三段。图片资源就绪事件单独处理其固有尺寸变化。

Pi 上 CPU 和 GLES 配置分别完整构建，CTest 各 12/12 通过；通过新属性存储和绑定索引的 headless V3D 客户端仍报告 `frame=2 presented=3 images=1/1`。

## 第三段当前结果

Scene 的 `Build` 现在把稳定 NodeId、属性派生状态和上次几何复制为 `SceneSnapshot`。`LayoutEngine` 单独计算布局与文字 shaping；Scene 只在 Layout dirty 时调用它，并将结果写回用于命中。`RenderTreeBuilder` 从 snapshot 构造带来源版本、几何、裁剪及视觉图元的 Render Tree，复用来源与几何均未变化的节点记录。`DisplayListBuilder` 单独遍历 Render Tree 生成命令；Scene 不再直接生成绘制命令。

当前复用是结构边界，尚不是完整增量渲染：每次需要提交时仍复制整棵 snapshot、构造 Render Tree 并生成整张 DisplayList；节点级 dirty 传播、布局边界、DisplayList 分块缓存和遮挡裁剪需要在 Pi 实测后逐步加入。仅改绘制属性时跳过布局和 shaping，动作变化仅更新命中状态而不提交。新增独立 Render Tree 与 DisplayList 单元测试，验证命令顺序和节点版本复用。

Pi 上 CPU 与 GLES 配置均完整构建、CTest 各 13/13 通过；headless V3D 客户端探针报告 `GL renderer=V3D 4.2.14.0`、`configure=2 frame=2 presented=3 images=1/1`。

## 第四段当前结果

[DisplayList 绘制契约](DISPLAY_LIST_CONTRACT.md)明确了进程内生命周期、坐标、颜色、绘制顺序、裁剪/变换栈以及资源就绪要求。Skia 共享回放器按 `ResourceId` 查找字体与图片；文字 shaping 可指定同一个字体 ID，删除了仅接受字体 ID 1 的约束。CPU 与 GLES 仍复用同一套命令校验和回放代码，GLES 仅负责 GPU 画布与提交。新增非默认字体、缺失字体和缺失图片测试。

Pi 上 CPU 配置 CTest 13/13，GLES 配置 CTest 14/14；GLES 专属离屏测试用同一列表对比 CPU 与 GPU 回读的纯色矩形、裁剪内部像素。headless Wayland V3D 探针仍报告 `GL renderer=V3D 4.2.14.0`、`configure=2 frame=2 presented=3 images=1/1`。此像素测试只覆盖纯色和裁剪；文字、图片的逐像素容差仍待后续扩展。

## 第五段当前结果

五个应用入口和 UI 模板已统一使用新客户端 SDK；ImGui 源码与链接、旧共享内存 UI SDK、WM 内 shell 专用绘制、控件 Scene 镜像和 slot 差分回放已删除。shell 由 WM 启动，按 Wayland 进程凭据授予固定层级，普通客户端不能通过 app_id 冒充。WM target 的源文件依赖检查已经启用。具体实现、功能差距和验证方式见 [APPLICATION_MIGRATION.md](APPLICATION_MIGRATION.md)。

本段完成的是生产绘制路径切换；原 demo 的 Slider、blur、图标、壁纸轮换和完整窗口管理联动尚未迁入。后续先在新架构中补齐实际交互与真实 surface 的窗口管理，再考虑增量布局和分块缓存。

## 2026-09-27 后续执行：Master 组件并行加载

上文为迁移阶段记录；当前图标/材质主题、BSP、统一 Host/待命池以及渲染优化阶段已有
后续实现记录。新的主线是 [Preview/Master 加载规范](MASTER_PARALLEL_LOADING.md)，
按准备/安装契约 → 单单元异步 Master → 组件图/资源调度 → 分阶段安装 → 业务异步
准备 → demo 与 Pi 测量推进。第一步已提交 `99101cf`；第二步单单元异步 Master
已提交 `f82ef5d`；第三步组件图、统一资源调度与会话预算已提交 `b4fdf5b`。
当前第四步已接入候选安装事务、稳定 deferred 区域挂载，以及共享所有者轮次的
Scene 构造/图片处理/实际 GPU 上传预算；完整 CTest 49/49、原生加载 18/18 及 SDK/
Host/待命池回归通过，已提交 `56704a5`。第五步已接入 Host 管理的业务工作与完成
通知；完整 CTest 50/50、原生业务 3/3 及加载/启动回归通过，规范与证据见加载文档
第 12 节，第五步已提交 `527df14`。第六步 Music 已拆分 critical/deferred 并接入
真实曲库异步工作；51/51 CTest、40 组直接 Host 与 24 组生产 launcher 对照、原生
回归均通过，0.1.0-13 已打包审计并安装，曲库/收藏和原有操作现场确认通过。完整结果与
下一阶段图形冷启动定位见加载文档第 13 节。

继续复用通用 syntax parser；加载声明由独立语义层编译为 LoadPlan，视觉组件仍编译
为组件模板。工作任务只产出不可变值；Scene、布局、GPU 与 Wayland 保持所有者线程。
旧单文件输入归一到同一管线，不恢复 ImGui、WM 应用树或旧 `.prismb` 渲染路径。

第四步在所有者线程分轮构造 detached Scene，安装前以最新主题、视口、typed binding
做整体预检；主题或事务版本变化重建候选，取消/失败保留原界面。Master 真正呈现后
才准备 deferred，按依赖在稳定 Region 边界挂载子树；未替换节点保持身份，未挂载
的声明绑定保留最新值，失败不发布半棵树。它没有引入节点增量布局或 DisplayList
分块缓存。

Host 的完整 Pump 由显式 owner work turn 包围，前后安装与前端上传共享节点、资源
数量、上传字节及 CPU 截止时间，不能在同轮重新取额度。GPU 上传指在所属 EGL/
Ganesh 上下文创建、保留并 flush/submit 实际纹理；CPU 图片注册不计作已上传。
无 Preview 的首帧须先完成 configure，再以 `Deferred` 保留请求、分轮上传，完成后
才能产生像素提交及真实呈现。大图片原子超额和不可抢占的预检/库/驱动调用仍须计数
与说明，不宣称硬实时或性能收益。具体默认预算与接口见
[APP_HOST_RUNTIME.md 第 13 节](APP_HOST_RUNTIME.md#13-第四步安装事务与所有者线程预算)。

## 2026-10-09：模块、资源导入与 API 注册重设计（D1/D2 已实现）

现有通用语法、schema、Prepare/Link 与 Master 并行加载作为基础继续复用。新一轮
优先设计文档级 import/export、多文件多模块、资源来源与类型/属性注册，不以增加
几个字符串分支冒充模块机制。当前材质动画主线顺延，已提交视觉基线 `74dbbba` 保留。

- [模块/资源契约](DSL_MODULE_SYSTEM_DESIGN.md)：当前 SDK 唯一实现、内容锁定、词法作用域、
  资源包与线程/并行边界，不增加版本选择器。
- [类型注册与统一编译](DSL_TYPE_REGISTRY_DESIGN.md)：CatalogBuilder/Freeze、Descriptor、
  typed 身份/IR、当前属性契约、具名 handler、绑定热路径及各域迁移。
- [分批执行计划](DSL_MODULE_IMPLEMENTATION_PLAN.md)：D1–D8 的交付/回归/旧路径删除点。
- [设计示例](design/dsl-modules/README.md)：声明、组件参数、加载单元和资源引用。

D1 注册与 D2 文档 AST/语法已实现，来源/符号绑定/组件展开/资源包执行仍待 D3–D7；
现有应用继续按当前入口/schema 开发，不能将设计夹具当已支持 starter。遵循[首次 Release 前规则](RELEASE_POLICY.md)：内部修改同步迁移当前契约，
不增加版本号或历史兼容层。多版本模块/属性引用待首次 Release 后再设计实施；
运行时 generation、sequence、内容哈希及必要外部协议校验继续保留。


D2 的语法入口、最长限定名规则、SourceSpan、常量限制和验证结果见
[实施计划第 7 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#7-d2-实施记录2026-10-09)。
单根简写和多声明经同一 parser；当前消费入口不会忽略未绑定的 import/声明。
WSL ARM64 全量构建通过，Pi 最终同轮相关 14/14；下一步进入 D3 来源与模块图。

### D3：来源、模块图与内容锁（2026-10-09）

已实现 Memory/目录 SourceProvider、冻结 SDK/显式源模块索引、import 闭包、文件词法
查询和 typed 内容 lock；同名实现、私有/参数作用域、路径/依赖环/预算与摘要明确检查。
模块解析不初始化 Scene/GPU/业务库，Preview 不解析未引用 Master。资源 mount 只登记
元数据，实际 res:// 与资源包在 D6，组件展开在 D5，Host 切换在 D7。

WSL ARM64 全量构建 228 ELF，Pi 最终独立同轮 **17/17**，33 文件整轮前后核对。
接口、示例、失败轮与证据见[实施计划第 8 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#8-d3-实施记录2026-10-09)。
下一步 D4 统一 typed binder 与域 handler，不增加版本号、控件名称分支或读取回退。


### D4a：当前属性绑定与 Scene 契约（2026-10-09）

已实现 ValueContract/PropertyBinder、canonical 属性引用、默认/必填/来源与继承范围，
并让节点契约贯穿 Prepare/Link/Scene。Model 全目标预检、theme/state/transition 和
事务重建使用节点所属目录；原生槽的实际存储、来源、动画与失效能力在 Freeze 校验。
WSL ARM64 全量构建 230 ELF，Pi 冻结快照 25/25，测试独立于正式桌面。
D4 整体仍在进行：下一批 D4b 绑定模块声明/参数/常量/enum 与显式 model 槽，
D4c 再迁移扩展和域 handler；详情及失败/成功证据见
[实施计划第 9 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#9-d4-分批实现统一语义绑定2026-10-09)。


### D4b：值类型与模块 IR（2026-10-09）

已注册 scalar/enum、声明签名、常量/默认值、组件参数和显式 document model 槽，
输出保留注册身份/来源且脱离解析图的不可变 TypedModuleIR。不存在控件名称 dispatcher、
AST 改名或版本兼容分支。WSL 全量 ARM64 构建 232 ELF，Pi 原生冻结包 27/27。
D4c 扩展/域 handler、D5 实例化和 D7 Host/工具生产入口仍须继续。示例和验收证据见
[实施计划第 10 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#10-d4b声明值类型与不可变模块-ir)。


### D4c1：注册状态、过渡和手势扩展（2026-10-09）

ExtensionDescriptor/字段 role、注册 enum 语义映射及共享 ExtensionBinder 已接入 Prepare
与 TypedModuleIR；扩展名与参数名通过目录查找，运行策略按注册身份派发。canonical
PropertyRef 保证扩展别名不能绕过重复和冲突检查。WSL 全量构建 233 ELF，Pi 原生
同轮 29/29；首轮拒绝用例失败及修复证据保留。
下一批 D4c2 接 Contour/路径/附件，D4c3 接域；D5 代入与 D7 Host 入口仍待实现。
契约、语法示例和验收详见[实施计划第 11 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#11-d4c注册扩展与域分批执行)。


### D4c2：注册几何与附件（2026-10-09）

Contour/Move/Line/Cubic/attached-panel recipe 现通过 GeometryDescriptor/field role
及共享 GeometryBinder 绑定，删除独立几何名称分支。模块 IR 持有 canonical 轮廓/recipe
与注册身份，附件注册范围随值保留到 Scene 并在主题切换时验证。WSL 全量构建 234
ARM64 ELF；Pi 冻结包同轮相关原生回归 33/33。下一批 D4c3 接 Loading/Theme/Motion。
契约、示例和验收边界见[实施计划第 12 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#12-d4c2注册几何与附件-recipe)。


## 2026-10-09：D4c3a 注册域与 Loading

共享 DomainBinder 将注册字段/枚举/cases 绑定成拥有自身值的不可变域树；
LoadingDomainHandler 按语义角色生成纯 LoadDefinition。单文件 LoadPlan 与模块 IR
共用 binder/handler，作者 Interface.version 已删除且资源/starter/probe/测试同步。
WSL 全量交叉构建及 Pi 独立 RAM 原生 37/37 通过；未替换正式会话，没有视觉/GPU/FPS
验收。Theme/Motion 继续由 D4c3b/c 迁移，正式包 import 入口仍待 D7。


## 2026-10-09：D4c3b 注册式 Theme 域

主题声明及枚举集中注册，处理器不按作者声明/字段名判断。共享 Binder 保留定位角色
和 token 的拥有型范围/注册类型契约；ThemeDefinition 先验证所有配色外观，实际
MotionSet 匹配并通过完整验证后才产生快照。四主题、示例、技能引用及测试移除作者
schemaVersion，输出5保持不变。WSL全量构建及Pi独立RAM相关原生39/39通过，未改
正式桌面，未声称视觉/GPU/FPS验收。Motion域与正式模块入口分别待D4c3c、D6/D7。


## 2026-10-09：D4c3c 注册式 Motion 域

Motion声明/字段/Easing通过共享目录绑定，MotionDomainHandler按角色降低时序和完整
可选呈现配方。MotionDefinition拥有纯准备结果；跨文件const/强enum与单文件资源共用
Binder/handler。三包资源及当前示例移除作者version，输出/ABI值和必要wire检查保持。
WSL全量构建及Pi独立RAM相关原生44/44通过，未替换正式会话或声称视觉/GPU/FPS结果。
D4统一语义绑定完成，接下来实施D5组件实例化/展开，再接D6来源、D7正式入口与D8实机。


## 2026-10-09：D5a typed 组件展开

ExpandComponent 按 DeclarationRef/TypeKey 展开跨文件/模块组件，Core.Content 为注册的
编译期投影角色；参数、children、默认值和词法作用域不按作者控件名判断。每个投影有
独立实例/节点身份，保留模型参数约束，实际值代入后复核最终属性。纯准备无 IO/Scene/GPU。
WSL全量238 ELF，Pi冻结RAM相关45/45；用户明确要求忽略当前告警继续，本轮保留全部
供电读数和失败前置记录，未宣称电源稳定/GPU/视觉/FPS。具体契约与报告见实施计划第16节。
下一批D5b降低PreparedComponent、保留实例/模型约束并接owner安装更新及最终生成树预算。
