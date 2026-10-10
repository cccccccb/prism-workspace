# DSL 模块与资源导入设计（首次 Release 前）

日期：2026-10-10。状态：**D1–D7 已实现并通过各批相关门禁；D8 实体屏与启动/关闭/环境变化收束待完成**。基线为 `74dbbba`。
本设计优先于材质保留层与 Glass 动画工作；当前视觉配方保持。
本设计遵循[首次发布前版本规则](RELEASE_POLICY.md)：只有一个当前开发契约，不新增
版本号，不实现历史 API 兼容。import/export、来源/符号查询、typed 组件展开和 Prepared/Scene
模型契约已实现；资源目录/包与 typed 数据导入已实现；正式 Host、主题/动效、共享面板与作者工具入口已统一；D8 仍待验收。
当前注册接口见实施计划第 6 节，文档语法与验证见[实施计划第 7 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#7-d2-实施记录2026-10-09)。
当前来源/模块/锁接口及边界见[实施计划第 8 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#8-d3-实施记录2026-10-09)。
配套：[注册与编译设计](DSL_TYPE_REGISTRY_DESIGN.md)、
[执行计划](DSL_MODULE_IMPLEMENTATION_PLAN.md)、[完整示例](design/dsl-modules/README.md)。

## 1. 目标与设计起点的差距

下表保留设计起点；最新进度以[实施计划](DSL_MODULE_IMPLEMENTATION_PLAN.md)为准。
D7c3 已删除旧 AOT 工具，当前离线命令见[作者工具](DSL_AUTHOR_TOOLS.md)。

| 领域 | 设计起点源码事实 | 本次目标 |
| --- | --- | --- |
| 通用语法 | 已有 Document AST、import/export、参数、调用值及 SourceSpan；名称保持不透明 | 文档级 import/export、限定名、组件声明及多个导出；parser 不认识控件 |
| 属性元数据 | `dsl_schema.cpp` 已集中类型、范围、dirty、允许属性 | 可注册、可冻结、有类型/属性语义身份的当前目录，而非不断扩大的固定表 |
| 特殊语义 | `dsl_frontend.cpp` 对 Contour、state、gesture、transition 等有名称分支；Button 展开集中在编译器 | 按类型角色、附加声明和注册的具名 lowering 策略派发 |
| 多文件 | `LoadPlan`/Master 调度器支持 layout、critical/deferred 文件与 Slot | 在既有并行准备之上增加可复用导出、依赖闭包和词法作用域 |
| 资源 | 包路径校验、异步图片解码、图片 generation/lease 已存在 | 用统一来源接口读取 DSL/模块/资源包；不把资源来源等同于 GPU 租约 |
| 版本 | Interface/Theme/MotionSet 作者版本参数已由 D4c3a/b/c 移除，当前单一契约 | 同步统一当前契约，移除作者版本参数；不增加编号或保留历史读取分支 |
| 工具 | `prism_aot_tools`/`prism-compiler` 仍编译旧 parser 并输出 `.prismb` | 迁移后工具与 Host 使用同一前端，关闭旧工具编译路径 |

“多文件加载”已经有基础；本次新增的是模块语言和解析体系。不会把已有并行加载
重新实现为同步 include，也不会把客户端 DSL、业务控件或场景树放入 WM。

核心约束：名称只在符号解析和诊断时使用。解析成功后以 ModuleInstanceId、TypeId、
PropertyId 等有类型身份工作；渲染线程不查字符串、不解析 import。
人类可读的名称仍需在注册处声明，不能靠消灭名称而消灭语言。

## 2. 当前版本规则与内容身份

Prism 尚无已发布 Release。产品、SDK、DSL、Host、WM 和内置模块作为一个未发布
开发版本整体演进：涉及契约时同时修改生产方、消费方、工具、资源和测试，不为内部
重构增加 API/grammar/schema/package/ABI 编号，不实现旧版 API 视图或协议回退。

现有版本字段和值暂保持，不回滚历史编号，也不因为字段已经存在就继续递增。当前
Theme/Wayland/业务消息按配套实现严格校验；外部协议的版本/能力遵循自身要求。
这些校验不构成维护旧 Prism Release 的承诺。

以下信息现在仍需保留，但它们不是发布版本：

| 身份 | 作用 |
| --- | --- |
| Catalog 内容摘要 | 确定本次注册目录及实现 |
| 模块/源/资源摘要 | 避免同名不同内容混用，建立准确缓存键 |
| Git commit/构建指纹 | 追溯已构建与已验证的开发快照 |
| UI load/image generation、epoch、sequence | 异步结果、资源与呈现采用归属 |

模块 import 现在只解析当前 SDK/应用声明提供的唯一实现；模块内容锁定用于构建复现，
不承担旧发布版本兼容。首个 Release 之后的演进需求放在第 11 节，不进入当前 schema。

## 3. import 与当前模块解析

### 3.1 语法

```prism
import Prism.Core as Core;
import Prism.Controls as UI;
import "./ui/Toolbar.prism" as Toolbar;
import "res://org.prism.notes.widgets" as Notes;
import resource "res://org.prism.notes/assets/cover.png" as Cover;
```

- `import Module.Name` 从冻结目录查当前模块；文件/资源 URI 从 SourceProvider 读取。
- 当前语法不提供 version selector；所有类型、属性和域声明使用配套 SDK 的当前契约。
- `as` 首批必填，别名在当前文件内唯一；不做星号导入和隐式传递导出。
- 相对文件只导入显式 export 的符号，不拼接文本，不泄漏文件内部 import。
- 无路径的 `res://authority` 必须有已注册模块清单入口；带 `.prism` 路径的是源文件。
  数据文件必须使用 `import resource`，不因内容或扩展名自动执行 DSL。
- import 在顶层、声明之前；同别名重复导入报错。

### 3.2 唯一当前目录

每个模块名在本次解析目录中只能对应一个已验证实现。出现同名不同摘要的声明时报错，
不能后注册覆盖先注册，也不自动装载第二个历史实现。别名只是词法名称，不是版本分支。
相同来源/内容的不可变结果可去重；不同来源上下文必须区分，不能只按显示名称缓存。

目录只由当前 SDK 和应用显式模块索引构成，不搜索任意系统目录、不联网求解依赖。
构建记录每条 import 的确切来源、内容摘要与 ModuleInstanceId，组成内容 lock。
源码模式在加载事务开始解析并冻结，运行中目录不被隐式替换。切换开发实现应重新
构建配套产物并开启新加载事务；内容不匹配时明确失败，不回退旧实现。

### 3.3 词法与依赖隔离

每个文件有自己的 import 环境；模块内部依赖在其自身作用域解析，调用者别名不重新
解释模块源码。模块公开导出与私有声明严格分开；同名符号需要限定，不能猜测来源。
import 图和组件实例化递归均检查循环，错误携带完整依赖路径。不以部分初始化模块
解决环，也不为当前开发版实现历史版本依赖求解器。

## 4. 当前属性契约

`UI.Button(padding: 12)` 的 padding 只在当前 Button 描述符中解析。每个属性有明确的
语义身份、值类型、单位、默认值、允许值来源、校验、绑定/状态/动画能力及降低到内部
字段的规则。没有 introduced/removed 范围、旧版属性视图或兼容映射表。

改名、改变默认值或调整单位时，同批修改注册、模板、应用、工具、测试与文档；不保留
旧拼写作兼容入口。typed PropertyRef/PropertySlot 保证名称只在解析阶段查表。

重复赋值按 canonical 槽检查，覆盖 named/positional/modifier/binding/state；绑定更新
也必须验证类型和范围。state/transition 使用同一属性描述符和插值能力，不另查字符串。
不存在的属性、错误值或缺失能力直接报错，不通过旧属性语义重试。

首次 Release 后再根据实际发布契约考虑多版本属性引用，当前 parser/binder 不实现
`Compat.Button.padding` 一类旧 API 语法。

## 5. 文件、导出、组件与作用域

```prism
import Prism.Core as Core;
import Prism.Controls as UI;

export component Toolbar(title: Core.String, saveAction: Core.Action) {
    UI.HStack(spacing: 12) {
        UI.Text($title, font: 18)
        UI.IconButton("save", action: $saveAction)
    }
}
```

- 一个文件可有多个具名 component/const/document 导出；未 export 的声明是私有的。
- component 声明公开的强类型参数、常量默认值和 children 契约；内部展开为基础节点，
  不创建额外进程、surface 或计时器。首次不支持可执行函数、循环和任意脚本求值。
- `$title` 是组件参数引用。接口根可声明 Host model binding；子组件只能通过参数
  接收它，不能偷偷捕获调用方同名 binding。参数若传入 binding，则保留类型化依赖。
- 普通标识值按预期类型解析为 enum/type/const/component 等符号；不做未知字符串回退。
  Action 的字符串字面量在描述符边界转换为 typed ActionRef，业务协议仍可保留现有名称。
- 模块加载无初始化副作用；导入不会实例化组件、注册业务回调或请求窗口权限。
- 参数与私有声明遮蔽规则显式；禁止与本文件 import 别名/导出符号冲突。
- children 参数使用 `Core.Nodes`；调用点子块传入该参数，模板中以已注册的
  `Core.Content($children)` 展开。Nodes 只用于编译期结构，Host 不能当标量 binding 更新。
  首版只有一个默认 children 槽，多个命名槽另行扩展。
- 每次实例化有独立实例路径、绑定和节点身份。共享模板不共享交互状态；异步完成顺序
  不得影响实例 ID、绘制顺序、作用域或事件目标。

`$` 引用首版只允许声明引用及限定路径，不变成任意 JavaScript/C++ 表达式。
常量展开和参数替换均有深度/节点/字节预算；“复用模板”不能绕过最终树的现有限制。

### 5.1 首版语法边界

下列是结构性 EBNF；词法转义、数字/颜色边界沿现有严格语法扩展，仍须单独测试。

```text
Document       := Import* (Declaration+ | Node) EOF
Import         := 'import' ['resource'] ImportTarget
                  'as' Identifier ';'
ImportTarget   := QualifiedName | String
Declaration    := ['export'] ComponentDecl | ['export'] ConstDecl
                | ['export'] DocumentDecl
ComponentDecl  := 'component' Identifier '(' ParameterList? ')' '{' Node '}'
ConstDecl      := 'const' Identifier ':' QualifiedName '=' ConstantExpr ';'
DocumentDecl   := 'document' Identifier ['(' ParameterList? ')'] '{' Node '}'
Parameter      := Identifier ':' QualifiedName ['=' ConstantExpr]
Node           := QualifiedName Arguments? ['{' Node* '}'] Modifier*
Arguments      := '(' Argument (',' Argument)* [','] ')' | '(' ')'
Argument       := [Identifier ':'] Expr
Modifier       := '.' QualifiedName Arguments
Expr           := Literal | QualifiedName | '$' QualifiedName | List | CallExpr
CallExpr       := QualifiedName Arguments
QualifiedName  := Identifier ('.' Identifier)*
```

限定名按最长序列解析，不查询控件目录。`Visual.state(...)` 是限定类型调用；
裸节点加 modifier 写 `Visual().state(...)`。已有参数或子块会明确边界，
例如 `UI.Card { UI.Text("x") }.padding(12)`。modifier 的括号不可省略。
声明关键字按结构位置解释，允许 `component:` 属性和 `UI.document` 等限定成员；
布尔字面量保留。D2 的具体词法、源码位置和预算见实施计划第 7 节。

ParameterList/List 沿逗号分隔规则；ConstantExpr 只能是类型允许的纯常量/常量引用，
不能包含 model/参数 binding 或组件实例化。空 Nodes 默认 `[]` 是编译期结构值。
document 参数声明显式 Host model 槽；只接受已注册 scalar/enum 类型，默认值为纯常量，
无默认值的槽由 Host 在安装前提供。document 内 `$title` 解析为自身 model 槽，component
内 `$title` 解析为自身参数槽；限定 `$model.title` 不会隐式创建 model。组件通过参数传递
依赖，不能捕获调用文档的同名槽。签名解析由目录完成，不按 String/Number 名称分支。

resource import 的目标种类等由语义层校验。单根 Node 是同一语法中的简写入口，
产生同一种文档 AST 和默认导出；不是 legacy parser 或按版本选择的 normalizer。

component 的根须注册为视觉节点或可展开模板；document 的根由入口期望角色校验，
可为 Loading、Theme、Motion 等域声明。`document` 不硬编码某个域名称；新增域不增
语法关键字。源文件入口以 SourceRef + 导出符号指定，URI 与 `#Export` 先分成 typed
结构，再由 Provider 处理无 fragment 的路径；资源条目路径本身不接受 query/fragment。
限定 CallExpr 是声明式调用值，不等于允许任意对象方法或可执行函数。

## 6. 资源导入与来源接口

### 6.1 两类导入

```prism
import "res://org.prism.notes/ui/Section.prism" as Section;
import resource "res://org.prism.notes/assets/cover.png" as Cover;

export component CoverView() {
    UI.Image(Cover, width: 240, height: 160)
}
```

此片段假设同文件已 import UI。第一种导入 DSL 导出，第二种产生 typed ResourceRef。
ResourceRef 保存来源实例、规范路径、内容摘要、资源种类和媒体类型；编译阶段不产生
ResourceId、GPU 纹理或 SkImage。图片、字体和其他资源由属性期望种类限制；音频等
未接入的消费者即使能导入字节，也不能假称已经可以播放。

### 6.2 来源与路径规则

统一 SourceProvider 提供模块清单、源文档和资源的读取接口：

| Provider | 来源 | 行为 |
| --- | --- | --- |
| PackageDirectoryProvider | 当前已验证应用/模块根 | 相对源路径与目录资源 |
| ResourcePackProvider | `.prismres` 只读包/索引 | 按条目读取 DSL、图片等，支持内嵌字节来源 |
| SdkCatalogProvider | 当前 SDK 的冻结模块目录 | 内建模块/描述符/标准组件及资源 |
| MemorySourceProvider | 编辑工具、测试、Host 显式输入 | 仍带虚拟 URI、摘要和预算 |

`.prismres` 首版采用**有界索引 + 未压缩只读条目**；压缩、签名和网络 Provider 不是
第一版目标。索引的 typed DTO 包含路径、种类、media type、offset、size 和 sha256，
检查当前布局、条目重叠/越界/重复、总预算及条目摘要；不直接把外部偏移当裸指针使用。
内嵌同一资源包使用相同 Provider，不再单独设计一套解析器。

资源包头、索引字节序/编码及实际打包工具已在 D6c 固定当前格式，见
[资源包契约](DSL_RESOURCE_PACK.md)；不新增格式版本号，容器布局不进入 DSL parser。
首版索引默认最多 1 MiB、8192 个
条目、资源包最多 256 MiB；DSL 条目仍受 1 MiB 源限制，图片仍受现有单张/解码预算。
这些是有界默认值，不是性能保证；不同消费者仍按自己的资源种类与额度检查。

相对路径以当前源文档所在目录解析，不以进程 cwd 或应用包根猜测。允许 `./`，
首版拒绝 `..`、绝对路径、NUL、无效 UTF-8、反斜线与编码分隔符。目录来源在打开文件
后再次核对所属根、文件类型、大小和内容身份；不只做一次字符串前缀检查。

`res://authority/path` 的 authority 在当前模块实例的已验证 mount 表中解析；mount
绑定资源包来源及内容摘要。不同来源上下文可使用相同逻辑 URI，但缓存必须包含来源实例
和内容身份，不能只按 URI 合并。不存在的 mount、路径或数据种类明确报错。
资源模块的短 URI `res://authority` 只解析索引中明确的目录入口条目，不遍历目录找入口。

不会自动 import 任意 `.so`，也不会自动从网络获取依赖。业务动态库仍由现有 Host
业务 ABI 加载；导入控件模块不等于获得 shell、文件服务或 session 权限。

### 6.3 三种不同的保活

- SourceLease：不可变源字节/资源包映射在解析及编译期间存活。
- CatalogLease：描述符、适配器代码及导出签名在 Prepared/Scene 引用期间存活。
- Render resource lease：现有图片 generation、上传/释放顺序及将来的材质租约。

前三端数据不能因为“资源 import 已成功”就提前宣称 GPU 上传或 Glass 动画已支持。
本次资源导入为后续材质工作提供身份基础，GPU 资源继续由既有所有者线程管理。

## 7. 清单与内容锁定

模块清单 `prism.module.json` 包含模块 id、当前依赖、导出签名/来源、资源 mount 和
要求的能力。不新增 version、apiVersion、grammar_version 或 format_version 字段。
内建 native descriptor 来自 SDK 注册代码，普通 JSON 不能指定函数地址或加载动态库。
清单、描述符、源文件和资源索引均参与实现摘要；同名实现不能凭名称绕过内容核对。

应用包的现有版本字段和值保留。新增 frontend 元数据直接作为当前未发布契约修改，
同批更新 Host、包工具与所有应用，不增加包格式或 DSL 语法编号。概念字段如下：

```json
{
  "master": "master.prism#Master",
  "preview": "preview.prism#Preview",
  "lock": "prism.lock",
  "module_indexes": ["modules/index.json"],
  "resource_packs": ["notes.prismres"]
}
```

此为未来 frontend 字段的设计形状，不是当前可安装 manifest。现有业务 `.so` 的 module
字段与 UI module 含义不同，继续由 Host 管理。导入不直接发出 IO/GPU 操作或取得权限。

`prism.lock` 是 typed ModuleLockDocument，记录：

- 本次 SDK/Catalog、编译器实现与目标能力的内容指纹，不新建语义版本编号。
- import edge 的来源文档、ModuleInstanceId、模块身份与实现摘要。
- 导出/descriptor、源文件、资源 mount 身份与依赖关系。
- Preview/critical/deferred 的可达闭包。

用 typed JSON 结构读写；拒绝重复 key、未知字段、类型和范围错误。lock 与源码、SDK
内容不符时重新构建配套产物或明确失败，不尝试旧版解码器。它可复现一个开发快照，
不保证未来二进制读取旧快照。内容 hash、资源 generation 等保活身份仍然有效。

AOT 与源模式应产生同一种 PreparedModule/FrontendBundle；当前没有持久编译缓存，
离线工具只检查当前模块候选，旧 `.prismb` 输出链已删除。后续持久结果不保存函数
指针、原始 C++ variant 布局或裸 pointer；读取时校验当前
内容身份、能力和布局并绑定本地目录实现，不新增二进制兼容版本分支。

## 8. 模块图、并行准备与 Preview

```mermaid
flowchart TD
    S[包元数据与冻结 SDK Catalog] --> R[来源读取与 import 解析]
    R --> G[内容固定的模块依赖图]
    G --> T[导出签名与注册描述符解析]
    T --> C[可并行的模块语义编译]
    C --> P[不可变 PreparedModule 与 LoadPlan]
    P --> U[UI 所有者线程链接 事务安装 绑定]
    U --> F[不可变 FramePacket]
    F --> W[渲染线程 Skia回放与Wayland提交]
```

这里有两种图，必须分开：

1. **import 图**：定义符号/API/源码依赖。它决定何时可编译，不决定显示顺序。
2. **LoadPlan 图**：决定 critical/deferred、after 和稳定 Slot 的安装时机。

import 一个模块不等于实例化它的所有组件或等待全部资源解码。`Load.Unit` 可引用
导出的组件及参数化调用，编译成现有 LoadUnit；Slot 的布局顺序仍是权威顺序。
Unit 间 after 继续表示实际准备/挂载依赖，不自动复制 import 边。

Preview 只读取自己的依赖闭包和锁定元数据，不等待 Master/deferred 的完整编译；
标准轻量模块的目录/签名可由 Host 预热。Master 的独立模块 CPU 任务复用 TaskScheduler，
不按每个小控件新建线程；签名可用后并行编译依赖就绪单元。大库应提供经验证的导出
签名索引，否则读取它的大源码确实有成本，不能承诺 import 天然零成本。

Prepare 得到的是独占输入、不可变输出；模块解析/CPU 编译不接触 Scene、NodeId、
FT_Face、Skia、EGL、Wayland。现有 UI 安装预算、render worker 所有权、图片队列屏障、
真实提交/呈现及任务终值门禁保持。新增 SourceProvider 不得把解码搬回 UI 同步调用。

编译缓存键至少包含源内容、传递依赖/内容 lock、Catalog descriptor 语义摘要、语法/
编译器修订和目标能力；不能只用文件名/mtime。模板可共享，实例与绑定状态不可共享。
主题 token 保持延后引用，切换明暗/材质不重新选择模块实现、不烘焙旧主题到 Prepared。
热更新先准备候选新事务，完整校验后替换；旧 Scene 及引用中的 catalog/资源继续保活，
失败保留旧界面。首版不提供任意执行中注册表突变或跨代半树替换。

## 9. 诊断、限制和验证边界

Diagnostic 保存 code、SourceId/URI、起止行列、import trace、类型/属性符号和实例化链。
例如 E_PROPERTY_TYPE_MISMATCH 应说明参数位置、当前属性期待类型、实际类型与来源，
不只输出“unsupported property”。不要增加当前没有消费者的版本选择诊断。

合并模块后继续检查节点/深度/效果/绑定/资源限制；增加 import 深度、文件数、总源
字节、导出数、实例化次数和编译 retained bytes 限制。默认继承每文件 1 MiB、整次
Master 源 8 MiB、最终树 8192 节点与 64 层；新增模块实例上限 128、唯一源文件 256、
import 深度 32。实例化栈最多 64 层；拆文件不能绕过整次预算。
每种值继续校验有限性与范围；共享/缓存字节必须正确计费。

示例仅作为设计夹具，不安装、不纳入当前 schema，也不以 JSON/文档检查宣称 DSL
实现或 Pi 测试通过。模块来源与注册机制的实施门槛见执行计划。

## 10. 当前契约直接迁移

1. 注册目录成为唯一 schema 来源，当前 Kind/DslProperty 可继续作为内部 lowering 目标。
2. parser 只维护一套 Document AST；单根调用简写和声明式入口是同一语法，不建立
   grammar_version 分派、旧语法 normalizer 或“新解析失败再试旧解析”的路径。
3. 变更相关领域时直接修改标准模块、Host/SDK、主题/动效、内置应用和测试；作者的
   Interface/MotionSet/Theme 版本参数统一移除，不建立旧参数到新 API 的转换表。
4. 工具与 Host 接同一前端后删除旧 AOT parser/output target，更新全部包工具与 starter。
5. 当前能力校验、内容/代际核对和实际呈现门禁继续保持；代码切换失败不能通过旧引擎
   或旧 schema 回退掩盖。开发快照的失败与证据照常保留。

不新增材质动画、native 插件 ABI、触控、脚本 VM 或节点增量布局。先完成模块/注册
主线，再继续材质来源与保留层工作。

## 11. 首次 Release 后的版本需求（当前不实施）

首次 Release 冻结公开契约后，再依据真实发布历史设计模块版本选择、默认当前 SDK
最新 API、多版本模块隔离和显式属性旧契约。届时确定 SemVer、兼容窗口、适配器与
对应测试；现在只保持 ModuleId/PropertyRef/目录职责清晰，不添加空版本字段或兼容类。
这保留原始长期需求，也遵循当前单一未发布版本的开发方式。


## 12. D5b 当前执行边界

类型化展开已可降低成 AST-free PreparedComponent，保留来源/实例表、已解析属性契约及模型
初值/运行时约束，随后接既有 LinkComponent/Scene/协作构造与候选安装。资源仍只保留 URI：
图片来源到 Prepared/owner 的正式解析待 D6b；生产 Host 的多文件入口切换待 D7。
不能把本步纯编译/CPU Scene 门禁视为所有应用已迁移或 GPU/视觉已完成。参见实施计划第17节。

### D6a 当前执行边界

统一 SourceProvider 已提供有界 ReadBinary；ResourceContext 从冻结模块索引和显式
application mount 解析当前源文件相对路径、authority 和直接依赖。ResourceRef 以来源
实例、规范路径、内容摘要等隔离运行时身份，SourceLease 保留不可变不透明字节。
`res://authority/file.prism` 已接模块图、导出和内容锁；Binary kind/media 只标识不透明
数据，不代表图片或字体已验证/解码。相关原生 53/53，详见实施计划第18节。

data import、图片属性/参数/常量的来源保留与 Prepared/owner 链接留 D6b；只读
`.prismres`/同格式内嵌来源/工具和短 authority 的明确目录入口留 D6c。整个 D6 尚未完成。

### D6b：显式数据导入与图片 owner 契约

所有资源 IO 在模块图来源阶段完成；语义绑定、组件展开和 Prepared 构建只读取不可变
快照，不猜测 URI 字符串、不按控件名称开分支。

```prism
import Prism.Core as C;
import Prism.Controls as U;
import resource "./assets/cover.png" as Cover;
const DefaultCover:C.ImageResource=Cover;
export component Album(image:C.ImageResource=DefaultCover) {
    U.Image($image).width(120).height(120)
}
export document Main { Album() }
```

- 数据别名属于文件作用域，不能当作命名空间或组件调用。相对路径相对于声明 import
  的文件；`res://authority/path` 检查 mount 和直接依赖。
- `Prism.Core.Resource` 表示通用二进制；`Prism.Core.ImageResource` 表示当前 PNG 图片。
  属性描述符注册期望种类、媒体集合与字节限额。泛型二进制常量不能隐式变成图片；
  原始导入别名在目标契约处分类。URI 字符串不是模块编译入口的资源值。
- 每图默认最多 256 个不同数据条目、合计 16 MiB、单项 16 MiB。重复别名共享字节；
  模块/来源实例/路径/内容/分类共同组成运行时身份。内容锁记录实际数据摘要、字节数、
  来源与 import 边，不记录进程内 provider instance。
- 只导入模块数据时捕获 manifest/mount，不加载无关 UI exports；后续普通模块 import
  再加载 exports。Preview 可保持自己的最小来源闭包。
- 资源常量、组件参数和默认值保留 import span。Prepared 只携带资源 lease、身份和
  诊断来源，不保留 AST、模块图、IR 或 Provider；编码字节计入 retained budget，
  Prepared 上限为 32 MiB。组合与安装按完整身份去重，不能只按 URI 合并。
- owner 线程分配 ResourceId，现有任务调度器异步检查尺寸、解码内存 PNG。上传、
  generation、取消、释放与 decoded lease 沿用既有流程。媒体头检查不代表解码成功；
  损坏 payload 在异步解码阶段失败。任务预留包含输入字节，取消后尚在运行的 worker
  输入不能因 owner entry 释放而漏记。
- 本步不扩展 Host model 资源协议；document 资源 model 和资源状态替换显式拒绝。
  编译期资源参数可传递。生产单文件入口仍按文件源加载，D7 统一迁移正式入口；
  不增加历史兼容层。资源包/内嵌来源及工具在 D6c 实现。
