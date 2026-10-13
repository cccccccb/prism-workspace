# DSL 模块与注册体系实施计划

日期：2026-10-10。状态：**D1–D7 已实现并通过各批相关门禁；D8 实体屏与启动/关闭/环境变化收束待完成**。基线 `74dbbba`。
根据最新要求，先完成本计划，再继续材质来源/GPU 保留与 Glass 动画。
遵循[首次 Release 前规则](RELEASE_POLICY.md)：只维护一个当前开发契约，不增加
版本号，不实现多版本 API、旧属性映射或新旧格式兼容层。

契约入口：[模块/资源](DSL_MODULE_SYSTEM_DESIGN.md)、
[注册/编译](DSL_TYPE_REGISTRY_DESIGN.md)。D1 当前接口见第 6 节，D2 文档接口见第 7 节，D3 来源/模块/内容锁见第 8 节；D4 属性、Scene、类型化 IR、扩展、几何及域绑定接口见第 9–15 节，D5 见第 16–17 节，D6 见第 18–20 节。D7/D8 仍按集成与实机门槛推进。

## 1. 批次与依赖

| 批次 | 交付 | 依赖 | 完成门槛 |
| --- | --- | --- | --- |
| D1 注册基础 | typed 身份、Descriptor、CatalogBuilder/Freeze、当前 schema 注册 | 当前基线 | 属性/组件查询只有一个目录来源，公开元数据不受 64 位限制 |
| D2 文档语法 | SourceSpan、Document AST、import/export/限定名/参数与声明 | D1 | parser 不识别控件；多导出和单根简写使用同一种 AST |
| D3 模块解析 | 文件来源、ModuleGraph、词法作用域、内容 lock DTO | D2 | 当前唯一实现、依赖环/符号/摘要校验，无版本求解器 |
| D4 统一语义绑定 | TypedModuleIR、PropertyRef/Slot、参数/扩展/域 handler | D1–D3 | 名称分支迁到具名注册策略；绑定与动画共用当前属性槽 |
| D5 可复用组件 | 导出组件、常量/参数/children、稳定实例身份 | D4 | 多文件、多模块复用，状态隔离与有界展开 |
| D6 资源包来源 | ResourceRef、只读资源包 Provider、内嵌来源、SourceLease | D3–D5 | DSL/资源从统一来源导入，路径/内容/来源隔离 |
| D7 Host/工具统一 | Master/Preview、LoadPlan、主题/动效、包工具与所有应用 | D4–D6 | 直接迁移当前契约，移除作者版本参数和旧 AOT 路径，同步 Skill/starter |
| D8 实机收束 | 有界 Pi 原生/实体屏验证、并行加载与启动数据 | D7 | 相关行为与输入通过，记录成本后继续材质动画 |

每批提交对应实现与行为证据；不把设计当已实现语法。改动契约时同步相关调用方和
测试，只有当前管线，不提供失败后切旧 parser/旧 schema 的回退。

## 2. 第一批 D1 的具体工作（已完成）

1. 拆分 ValueType、Module/Type/Property 身份与描述符接口；注册数据拥有自身生命周期。
2. 实现 Builder 注册、引用/重复/继承/依赖校验和不可变 Freeze，不加版本范围或兼容表。
3. 将当前 PropertySpec/ComponentSpec 注册为标准模块贡献。Kind/DslProperty 仍可作为
   内部 canonical lowering 目标，FindProperty/FindComponent 查询同一目录。
4. 把位置参数、默认 spacing、允许属性及能力归入描述符，按 typed 原语关系校验。
5. 本批不改 UI 效果或启用 import；新代码只使用唯一目录，不新增中央名称判断。

不要只增加 Registry 包装类，里面却继续保留两份不断增长的 schema。

## 3. 分批验证门槛

### D1 注册与冻结

- 当前属性类型、默认值、范围、允许组合与失效规则保持明确。
- 测试注册额外类型/属性无需改 parser；超过 64 个公开属性不溢出位移。
- 同名/同身份冲突、悬空引用、继承/声明环、无效描述符明确失败。
- Freeze 后不可变；并行只读，加载事务之间保活正确。
- 相关 DSL/控件/绑定/主题/动效行为测试，不仅检查类可构造。

### D2 文档语法

- 当前字面量、绑定、列表、通用 modifier 保持清晰语义。
- 多导出/限定调用、参数/默认值、typed const 和单根简写产生同一 AST。
- import 顺序/重复别名、非法 token、缺括号/分号、多文件 SourceSpan 准确。
- 未知类型名在语法阶段不被拒绝，由语义阶段定位；没有 grammar_version 分派。

### D3 当前模块与内容 lock

- 当前 SDK 目录和应用显式索引解析，私有导出、作用域/遮蔽与依赖环明确校验。
- 同名不同实现冲突，不自动加载第二个旧实现；不提供 version selector。
- 相同 URI 不同来源不串缓存；依赖/源码/描述符摘要变化使对应缓存失效。
- 内容 lock 的重复 JSON key、未知字段、错误类型或摘要篡改拒绝。
- 锁定某个开发快照用于复现，不自动兼容未来实现，不新增 SemVer/旧包测试矩阵。

### D4 语义绑定与热路径

- 每个当前属性按类型/单位/范围校验，canonical 槽覆盖位置/具名/modifier/binding/state。
- 绑定后续更新也校验，动画/绑定执行不反复查作者名称。
- Contour/state/transition/gesture、enum 和主题/加载声明经注册 handler 处理。
- 状态优先级、双向/连续值和插值能力严格按当前实现，不增加旧 API adapter。

### D5 模板与实例化

- 多导出、同组件多实例、跨模块嵌套与默认 children 槽。
- 参数 binding 有类型；子组件不捕获调用者同名状态；模板不共享交互身份。
- 节点与 painter 顺序由声明决定，不受异步完成顺序影响。
- 递归/展开/最终树预算检查，组合控件无需修改语法、Skia 或 WM。

### D6 来源与资源

- D6a：有界二进制读取、来源实例/内容身份、当前文件相对路径、authority/直接依赖路由，
  `res://` DSL 文件导入与内容锁。先确立来源边界，验证后推进下一段。
- D6b：typed data import、属性期望种类/媒体检查、参数/常量的资源来源保留、
  AST-free Prepared/组合与 owner 链接、数据资源内容锁；不能再只用 URI 去重。
- D6c：`.prismres` 只读包、同格式内嵌 Provider 与打包工具，复用前两段的路由/身份。
- 目录/资源包/内嵌来源产生相同语义，data import 不执行 DSL。
- 当前索引/条目边界、重叠、重复、摘要、媒体种类、mount 和路径检查。
- 来源上下文隔离；SourceLease/CatalogLease 与 renderer lease 职责明确。
- 读取取消、内容变更和预算不能产生半截结果。
- 图片依旧走异步解码和 generation/上传/释放确认，不把 import 当 ready。

### D7/D8 集成与实机

- Preview 只等待自己的闭包；Master critical/deferred/Slot 和安装预算保持。
- 内置 UI、provider、主题/动效、Host、工具、应用/测试与当前契约同步迁移。
- 作者控件版本参数移除；当前协议布局配套，已有版本值不递增，不维护历史读取分支。
- 候选失败、目录换代、主题/scale/尺寸变化和关闭取消收束到明确状态。
- Notepad 文件任务/输入恢复/开合、shell 权限、待命池和实际呈现回归。
- 对照开发快照测解析/编译/缓存/保留字节与提交/呈现成本，不把构建或 60Hz 当 FPS。

## 4. 当前直接迁移与未来边界

FindProperty/FindComponent 可作为查询当前目录的薄封装，不再维护独立 schema。
Document AST 支持单根调用简写，不新增 legacy-normalizer、旧版本字段映射、双包格式
读取或兼容属性注册。旧 AOT parser/`.prismb` 工具目标在统一工具接入时直接删除。

涉及某处旧内部兼容代码时，统一到当前实现并同步测试；不会在这次文档修订中盲删
无关生产代码，也不回滚此前提交的编号和测试证据。
首次 Release 后才根据发布契约推进多版本模块/属性和兼容支持。

## 5. 开发与部署边界

- D1 修改注册目录与相关 Prepare 接口；Pi 只运行独立 RAM 测试包，不替换现有桌面或备份。
- WSL 源码/ARM64 构建，Pi 限时原生/GPU/实体屏验证。
- Pi 运行冻结开发快照期间，WSL 可以构建下一快照；这是内容不同，不递增发布版本。
  整轮前后全量校验、单项前仅校验依赖，保留失败与范围。
- 每批执行代码规范和相关行为测试；生产 C/C++ 每文件最多 800 行、具名 handler、typed JSON。
- 下一步 D4：统一类型/属性/表达式绑定与注册域 handler；继续维护单一当前契约。

## 6. D1 实施记录（2026-10-09）

注册基础已实施，当前文件入口/语法保持不变。`import`、Document AST、源模块解析与
完整 typed binder 仍分别属于 D2–D7，不能把设计夹具当作已经支持的程序。

### 唯一当前目录

- `dsl_identity.hpp` 提供 ModuleId、StableSymbolId、TypeKey/PropertyKey 与本地
  TypeId/PropertyId；本地索引仅在所属 CatalogLease 内有效，不能单独跨目录或序列化。
- `dsl_value_type.hpp` 分开语法值与存储值类型；`dsl_catalog.hpp` 定义拥有字符串/集合的
  PropertyDescriptor、TypeDescriptor、ModuleDescriptor 与原语能力。
- CatalogBuilder 收集受信声明；Freeze 深复制并校验重复名称/语义身份、缺失模块/属性/
  类型、显式模块依赖、继承/声明环、值类型/范围/default/枚举和原语能力，然后发布
  `shared_ptr<const FrozenCatalog>`。图遍历与继承展开使用依赖顺序，不递归展开长继承链。
- Builder 的后续修改只进入下一次 Freeze；既有快照不变。PreparedComponent 保持
  CatalogLease，编译并行只读。当前 lowering 输出独立 native 值，不借用描述符指针。
- 标准贡献拆为 `dsl_standard_properties.cpp` 和 `dsl_standard_types.cpp`。
  `FindProperty/FindComponent` 只查询 StandardDslCatalog；旧独立数组查询/schema 已删除。
- 公开属性集合使用 typed key 的动态集合，冻结目录无 64 位属性上限；实际验证 130 个
  注册属性。当前 Blueprint/Scene 的 uint64 mask 由 native target 派生，仍只表示现有
  DslProperty 执行槽，不把扩展 PropertyId 移位或强转成 DslProperty。
- 位置参数顺序、默认 spacing、允许属性、字符串枚举/长度、状态/transition 能力与
  label 类型引用来自描述符。属性按所属类型查找，跨模块同名属性不会污染标准控件。
  标准字符串规则注册一次，由语义准备和运行期值验证共同消费。

本批只接入现有 native lowering；没有 target 的扩展属性可以注册、查询和校验，
直接用于现有 PrepareComponent 时明确报错，不能声称已经支持任意运行期字段。
通用参数/default lowering、域/扩展 handler、Contour/state 等剩余中央名称分支、
model binding 的完整 typed 分析继续由 D4 完成；本批不引入兼容适配或版本号。

### 受信 SDK 注册示例

这是当前 C++ 注册基础示例，不是尚未实现的源码模块/动态控件插件 ABI：

```cpp
CatalogBuilder builder;
RegisterStandardDsl(builder);

const ModuleId module{"Example.Controls"};
builder.AddModule({module, {ModuleId{"Prism.Core"}, ModuleId{"Prism.Controls"}}});

const auto standard = StandardDslCatalog();
const auto *button = standard->FindType("Button");
TypeDescriptor tile;
tile.key = {module, StableSymbolId{1}};
tile.name = "LaunchTile";
tile.kind = button->kind;
tile.base = button->key;
tile.positional = button->positional;
tile.label_type = button->label_type;
builder.AddType(std::move(tile));

const auto catalog = builder.Freeze();
const auto prepared = PrepareComponent("LaunchTile(\"Run\", \"launch\")", {}, catalog);
```

模板基类在 Freeze 时展开允许属性；位置参数和 label 引用显式声明，不隐式继承
全部行为。该例新增注册即可沿通用 parser 和已有 Box/Text 原语准备，无需增加
`if (name == "LaunchTile")`。第三方源码模块仍等待 D2–D5 的作用域与组件实现。

### 验证结果与范围

- WSL GCC 14 ARM64 全量构建通过，记录 224 个 ARM64 ELF。
- 同一冻结开发快照在 Pi 相关测试 **9/9**：dsl_catalog、dsl_syntax、prepared_component、
  dsl_enabled、scene_transition、scene_state、load_plan、motion_contract、theme_compiler。
- 19 个文件、6,262,246 字节整轮前后校验通过；每项只校验声明的依赖。供电采样均为
  `0x50000`，当前标志为零；没有绕过当前异常门禁。
- 规范检查通过，最大生产文件 778 行。初始编译错误与过早暂存被门禁拒绝的记录保留，
  不与最终成功轮混合。Pi 验证冻结包期间，WSL 并行完成全量构建。
- 本轮是注册/语义/Scene 状态/主题契约验证，不是 GPU、Wayland、视觉或 FPS 验收。
  没有切换已安装桌面、递增版本号或创建新旧 parser 回退。

完整报告：`/home/ss/build/prism/validation/dsl-catalog-3716570108eadd9b-20261009T050345Z/REPORT.md`。
验证源码指纹：`3716570108eadd9b1f905808309f34410e916385e7680fc199d8cb61417fc1c6`。
本节和状态标注在构建后补记；验证使用的生产/测试源码与资源保持不变。


## 7. D2 实施记录（2026-10-09）

文档级语法已实现。模块来源、符号绑定、模板展开与资源读取仍按 D3–D7 推进，
不能把语法解析通过当作可以启动这些模块程序。

### 文档与源码位置接口

- `compiler/source.hpp` 定义 SourceId、SourceOrigin、SourcePosition/SourceSpan。
  offset 从 0 起，line/column 从 1 起，按 UTF-8 **字节**计数，范围为 `[begin,end)`；
  CRLF 计一个换行，单独 CR/LF 也计换行。URI 归 SourceOrigin 所有。
- SourceId 由调用方在来源集合中分配；独立解析默认 ID 为 1，不是全局计数或版本。
  同时解析多个文件时，调用方传入不同 ID，后续由 D3 来源集合统一管理。
- `ParseDocument(source, origin)` 返回 owned SyntaxDocument：imports 和
  component/const/document declaration variant；保留 public/private、参数、类型名、
  常量默认值、节点/参数/modifier/值/声明的源码范围。
- SyntaxValue 增加声明式调用值；递归 SyntaxCall 使用 `shared_ptr<const SyntaxCall>`。
  AST 复制可共享不可变调用，不借用输入字符串，也不在 parse 时执行调用。
- 参数默认值与 const 只接受字面量、限定常量名、递归纯列表；binding/call 明确拒绝。
  名称是否真是常量、值类型、作用域与能力由后续 binder 判断。
- import 必须位于声明之前，必须有 alias 和分号；重复 alias/文件声明/参数拒绝。
  模块、字符串来源和 resource import 保留目标，不读取文件、不查询控件 Catalog。

```cpp
using namespace prism::runtime;
auto document = ParseDocument(source, {SourceId{17}, "res://notes/ui/Toolbar.prism"});
// document.imports / document.declarations；解析不执行导入或组件。
auto root = ParseSyntax("export document Main { Text(\"Notes\") }");
```

### 单一语法与限定名规则

单根简写合成为名为 `Default`、标记 `implicit` 的导出 document；显式声明和简写
经过同一个 DocumentParser。`ParseSyntax` 是该 AST 的单根消费入口：只提取无 import、
恰有一个导出 document 的根。存在组件、常量、多个导出或 import 时明确要求 document
binding，不忽略它们，也不切回另一套 parser。显式单 document 已接入当前 Prepare/加载
入口；普通简写的加载头部识别继续避免提前解析完整视觉树。

限定名按最长名称读取，不能通过 Catalog、大小写或已知 modifier 名猜测语法：

```prism
UI.Text("Notes")                       // 限定类型名
Visual.state(when: "hovered")           // 类型名 Visual.state，不是 Visual 的 modifier
Visual().state(when: "hovered")         // 裸节点追加 modifier 要有 ()
UI.Card { UI.Text("Notes") }.padding(12) // 子块已划清边界
```

modifier 必须有参数括号，空参数写 `clip()`。当前裸节点 modifier 用例已直接迁移。
声明关键字按结构位置解释，`component:` 属性及 `component` 参数、`UI.document` 等
限定成员可正常读取；`true/false` 为保留布尔字面量。parser 不认识控件名或属性含义。

标识符为 ASCII `[A-Za-z_][A-Za-z0-9_]*`，字符串可包含原始 UTF-8；支持
`\n`、`\r`、`\t`、`\\`、`\"` 转义，拒绝未知转义和未转义控制字符。
数字沿当前十进制小数/有符号十六进制形式，颜色为 6/8 位 hex；数值转换不依赖 locale，
溢出/非有限值在词法边界拒绝。既有 Contour/recipe 的溢出测试同步为 Syntax 错误，
可表示数值的几何范围错误仍由 Semantic 阶段拒绝。

ParseDocument 保留 1 MiB 源、65536 token（含 EOF）、8192 节点、65536 参数/值及
`depth <= 64` 的结构/表达式嵌套预算（根为 0）；递归 CallExpr 不重置深度。词法/语法错误携带 URI、行列及
SourceSpan，Prepare/LoadDiagnostic 传递该范围；完整语义范围与符号绑定属于 D4。
现有旧 AOT 工具只复用扩展后的 lexer，独立旧 parser 的删除仍按 D7 安排；没有新增回退。

### 验证与部署范围

- WSL GCC 14 ARM64 全量构建通过，记录 **225 个 ELF**；不是 WSL 运行目标测试。
- Pi 最终同一冻结开发快照相关 **14/14**：dsl_document、dsl_catalog、dsl_syntax、
  prepared_component、dsl_enabled、scene_transition、scene_state、load_plan、
  dsl_contour、dsl_contour_recipe、checkbox、tiling_decoration、motion_contract、theme_compiler。
- 新测试实际读取五份设计 `.prism`，验证 import/多导出/参数/调用、未知名称、纯常量
  限制、源码保活、中文/CRLF/跨来源位置、错误边界及 token/节点/递归预算。
  fixtures 仅复制到 build/tests/fixtures，不安装到生产包。
- 30 个部署文件、10,421,158 字节整轮前后校验通过；单项只校验声明依赖，包括
  Checkbox 的模块参数和文档测试的五份 fixture。旧 AOT 测试改用 TMPDIR 并清理自身文件。
- 两轮失败分别保留：关键字误拒/裸 modifier 漏迁移/缺少模块参数，以及溢出错误阶段
  的旧断言。最终通过轮独立完整执行，不拼接旧轮结果。
- 规范检查通过，497 个生产文件、210 个测试文件，最大生产文件 781 行。
  WSL 全量构建与 Pi 测试并行。Pi 读数为历史 `0x50000`、当前标志零，未绕过当前门禁。
- 本批未递增版本号、部署正式桌面或修改 UI；不是 GPU、Wayland、视觉或 FPS 验收。

报告：`/home/ss/build/prism/validation/dsl-document-35a45a22609a4617-20261009T055607Z/REPORT.md`。
冻结源码指纹：`35a45a22609a4617de8f30242b9aaa0d45d7fb626da824d8c2c43d1a71d21124`。
本节及状态文档在构建后补记；生产/测试/资源及设计 `.prism` 字节与验证输入再次核对一致。

### 下一批 D3

先实现 Memory/目录/SDK 的统一 SourceProvider 与来源/摘要身份，再建立 ModuleGraph、
文件词法作用域、显式导出解析、环/重复实现检查与 typed 内容 lock。解析与来源读取
分开，名字通过冻结目录和文件符号表解析；不增加控件名称分支、版本选择器或隐式
加载任意动态库。组件实例化、资源包读取和 Host 全链切换仍按 D5/D6/D7 依赖推进。

## 8. D3 实施记录（2026-10-09）

来源、模块图、词法查询和 typed 内容锁已实现，最终 Pi 同轮验证 17/17。
这是独立的 `prism_dsl_module` 库；不构造 Scene、Skia/Wayland 对象或业务动态库。
完整 typed binder、组件实例化、资源包和 Host 接入仍分别由 D4–D7 完成。

### 来源与内容身份

`dsl_source.hpp` 提供 SourceProviderId、ContentDigest、SourceBlob/SourceLease 和
SourceProvider。调用方分配来源实例身份；逻辑 URI 只用于诊断，不能作为唯一缓存键。
MemorySourceProvider 拥有内容；DirectorySourceProvider 持有受信根目录 fd。两者经
同一个 Read 入口规范化路径、检查取消/1 MiB/UTF-8 与 NUL，并计算 SHA256，返回
`shared_ptr<const SourceBlob>`。它与 renderer/GPU 资源租约没有关系。

目录逐段 `openat/O_NOFOLLOW`，普通文件打开后再核对 `/proc/self/fd` 路径边界、
regular 类型、大小及读取前后 inode/size/mtime/ctime；FIFO/目录/链接明确拒绝。
允许 `./`，首版拒绝 `..`、绝对路径、反斜线、query/fragment、控制字符和百分号编码。
显式入口的 `#Export` 由模块层先分离，不传入 Provider。根目录必须为显式绝对路径，
不从 cwd/环境搜索。发布解析图前重新读取闭包文件和源模块清单，摘要变化即失败。
这些检查检测可观察变化，不替代文件系统原子快照；发布后的 owned 内容保持不变。

SHA256 使用 sysroot OpenSSL 的 `libcrypto`；CMake 查找 ARM64 依赖，不自行实现密码算法。

### 显式索引与不可变模块图

- ModuleIndexBuilder 从冻结 Catalog 登记 SDK 模块和 native 类型导出，来源实例与源码
  模块显式注册。原生类型由描述符产生，新增类型不修改 parser 或中央控件名称分支。
- 模块清单严格解析到 ModuleManifest：id、requires、exports、resources；重复 key、
  未知字段、错误类型/路径/导出种类/重复名称及元数据预算均拒绝，不接受版本字段。
- Freeze 检查当前唯一实现、必需模块、依赖环和资源 authority 冲突；不能覆盖 Prism
  或 Prism.*。保留资源 mount 元数据并纳入锁与摘要，实际 mount/资源读取留 D6。
- ApplicationModule 显式携带应用 ID、provider、root 与 dependency 白名单。模块 import
  只能使用其声明依赖；相对文件 import 属于导入者模块、相对导入者文件目录解析。
- ResolveModules 返回不可变 ResolvedModuleGraph，保留 Index/CatalogLease、SourceLease、
  Document AST、文件作用域、实际依赖边和所选入口。身份包含模块上下文、provider、
  规范路径和内容摘要；相同 URI 甚至相同物理文件在不同模块下仍拥有独立作用域。
- 显式 document 入口必须写 file.prism#Export；只有单根简写默认导出 Default。入口
  必须为公开 document。文件/模块环带完整路径，诊断保留 URI 与 import SourceSpan。
- 文件导入只读取该文件和它的闭包；源码模块导入读取清单列出的公开导出文件及其
  闭包，目前不按单个导出进一步裁剪文件体。不会实例化 UI 或提前读取无关 Master。
- 模块/文件/导入/总字节/深度上限分别为 128/256/2048/8 MiB/64；入口最多 32。
  调用方只能收紧。取消与读取失败不发布半截图。

### 文件作用域

`graph.Resolve(sourceId, SyntaxName, optionalOwnerDeclarationId)` 只查询已解析符号表，
不读取文件。非限定名查本文件声明；component owner 范围内可查该组件的参数。
`Alias.Symbol` 查导入模块的清单公开导出，或导入文件的 exported 声明。

参数不能遮蔽文件声明/import，私有声明不能跨文件访问，import 别名不自动转导出，
不捕获调用者作用域，也不隐式全局查找 SDK 类型。结果是 ModuleSymbol：native TypeKey
或本图 SourceId/DeclarationId/参数索引。SourceId、DeclarationId 都只在所属图内有效，
不作为持久锁身份。调用点的类型、属性、常量、enum、参数值和 modifier 绑定留 D4。
D3 批次时 SDK 只导出已注册的 visual TypeDescriptor；Core 标量/enum 已由 D4b 补齐，域类型仍待 D4c；
不会为 String/Nodes 等值类型伪造 visual Kind。

### 内容锁与缓存身份

`dsl_module_lock.hpp` 定义 ModuleContentLock 和模块/导出/来源/import/入口 DTO。
CreateModuleLock 收集目录、编译器、目标能力、来源实例/根、清单/应用定义、实际依赖、
公开导出、资源挂载元数据、源码摘要与入口。每模块 implementation 摘要包含自己的
定义/来源/import/导出/mount 以及依赖 implementation 摘要；整体 ModuleGraphDigest
还覆盖目录、编译器与目标能力。没有 dense CatalogId、裸 pointer、回调或 variant 内存。

目录摘要按语义 key 规范排序，包含模块、原语、全部属性范围/默认值/能力及类型引用；
注册先后和本地 ID 不参与，位置参数顺序保留。运行时 ResourceId 不能作为持久默认值
身份，带此类默认值的目录明确拒绝生成持久摘要，等待 D6 的稳定 ResourceRef。

Encode/Decode 均校验规范顺序、唯一性、预算、引用、依赖环和 implementation 摘要。
JSON 最多 1 MiB、深度 32；不使用旧解码器或版本分派。VerifyModuleLock 再与实际解析
图逐项比较，源码/依赖/目录/来源上下文/编译器/能力变化明确失败。锁不是签名，单独
Decode 成功不等于来源可信或当前磁盘内容一致；加载方必须重新解析实际来源并 Verify。
编译器内容摘要由受信调用方提供，D7 接入构建/Host 元数据，不能使用固定占位版本值。

```cpp
using namespace prism::runtime;
ModuleIndexBuilder builder(StandardDslCatalog());
builder.AddProvider(std::make_shared<const DirectorySourceProvider>(
    SourceProviderId{"notes-package-context"}, "/opt/prism/notes", "res://notes"));
builder.AddSourceModule({"notes-package-context"}, "widgets/prism.module.json");
const auto index = builder.Freeze();

ApplicationModule application{{"org.example.notes"}, {"notes-package-context"}, "ui",
                              {{"Prism.Controls"}, {"org.prism.notes.widgets"}}};
const ModuleEntryRequest entry{"Master", "Main.prism#Main"};
// compiler_binary_digest 来自当前编译器实际产物的内容摘要。
ModuleBuildContext context{compiler_binary_digest, {"Raster", "Text"}};
const auto graph = ResolveModules(index, application, std::span(&entry, 1), context);
const auto file = graph->Entries().front().symbol.source;
const auto symbol = graph->Resolve(file, {"UI.Text", {}});
const auto lock = CreateModuleLock(*graph);
VerifyModuleLock(DecodeModuleLock(EncodeModuleLock(lock)), *graph);
```

对应 Main.prism（此处完成来源与符号解析，实例化仍待 D4/D5）：

```prism
import Prism.Controls as UI;
import org.prism.notes.widgets as Widgets;
export document Main { Widgets.Section(title: "Notes") }
```

`res://` import、data import 和 `.prismres` 在 D3 明确 UnsupportedSource；逻辑 URI 可以
采用 res:// 形式用于诊断，不能据此宣称资源路由已执行。现有 PrepareComponent/Host、
主题/动效和旧 AOT 工具未在本批接新模块；没有新增运行回退或递增版本。

### 验证记录

第一轮 16/17：测试错误地期待 D3 拒绝别名与声明冲突，
实际已由 D2 parser 提前拒绝；失败包/日志与并行完成的全量 ARM64 构建保留于
`/home/ss/build/prism/validation/dsl-module-e88f066cb6bf176f-20261009T063815Z/`。
修正断言后另跑完整相关轮，不把上一轮的通过项拼入最终结果。

最终冻结开发快照结果：

- WSL GCC 14 ARM64 全量构建通过，记录 **228 个 ELF**；不是 WSL 运行目标测试。
- Pi 同轮 **17/17**，含新增 dsl_source、dsl_module_graph、dsl_module_lock，以及既有
  文档/目录/DSL/Scene 状态与过渡/加载/Contour/Checkbox/主题/动效/AOT 行为回归。
- 新测试覆盖实际文件/内存来源、SHA256 向量、UTF-8/路径/链接/FIFO/大小/取消/根移动，
  模块和文件闭包、私有/重命名导出、参数作用域、重复实现/依赖环/预算/内容变化，
  同 URI 的跨来源/同图跨模块隔离、Preview 避开损坏 Master，以及严格 lock JSON、
  依赖源码/目录默认值/目标能力/编译器摘要变化与资源 authority 元数据冲突。
- 33 个文件、12,280,854 字节整轮前后校验通过；每项仅检查声明依赖。失败轮独立保留。
  Pi 供电采样均为历史 `0x50000`、当前标志零，没有绕过当前异常门禁。
- WSL 全量构建与 Pi 测试并行完成；规范检查通过，513 个生产、214 个测试文件，
  最大生产文件仍为 781 行。`git diff --check` 通过。
- 本批不切换正式桌面/Host/AOT，不递增版本，也不作为 GPU、Wayland、视觉或 FPS 验收。

报告：`/home/ss/build/prism/validation/dsl-module-0939fd80a9f76077-20261009T064845Z/REPORT.md`。
冻结源码指纹：`0939fd80a9f76077f438b114c1b1bb5bb75468f1236dbe7dc45df5a691fc88d2`。
状态与结果在构建后补记；所有非 Markdown 输入再次逐项核对，与验证输入一致。
下一批 D4 接入当前图与目录，绑定类型/属性/参数/常量/enum/扩展域，统一表达式槽与
运行期更新验证；D5 再展开可复用组件，D6 接资源包，D7 迁移 Host 和全部作者入口。

## 9. D4 分批实现：统一语义绑定（2026-10-09）

D4 依赖已有 D3 图和当前目录，按以下三个可独立验收的小批实施；D4 整体只有三个
小批均通过才完成，不将单个属性绑定器当完整 TypedModuleIR。

| 小批 | 交付 | 边界 |
| --- | --- | --- |
| D4a 当前属性链 | canonical PropertyRef、统一 ValueContract/值绑定、位置/具名/modifier 的同槽检测、默认/必需属性、节点契约贯穿 Prepare/Link/Scene | 不展开源码组件，不启用新 Host 包契约 |
| D4b 模块类型化 IR | scalar/enum 注册、参数/常量/限定引用、声明签名与调用的 TypedModuleIR、显式 model 槽 | 基于 D3 作用域；不以 AST 改名/字符串替换模拟绑定 |
| D4c 注册扩展与域 | state/transition/gesture、Contour/Attachment 及域声明按注册 schema/具名策略派发，复用 D4a/b 属性槽 | 接口与语义在 D4，Host/主题/动效/工具统一生产入口仍由 D7 迁移 |

当前 D4a 要解决的真实问题：现有前端各自处理普通值/state/transition，部分静态/范围
规则写在中央编译器；Scene 再查标准目录，丢失传入 Prepare 的目录约束。准备时合法的
绑定更新可能因此越过该组件的限制。D4a 把来源能力、值范围与类型约束放回目录，
准备和运行期使用同一份契约；运行期使用预解析的 canonical 槽，不按控件/属性名反射。

保持一个当前契约，不增加版本、旧格式读取或新 parser 失败后回退；不改变动画时钟、
快照/渲染线程与资源所有权，也不把 AST、编译器或模块图带入 Scene/Skia。

### D4a 已落地的当前契约

- `ValueContract` 统一字面值/Model/Theme 来源、存储类型、数值与字符串范围、枚举字符串和默认值。
  `PropertyDescriptor` 继承值契约，补充 canonical native slot、state/transition 能力与 modifier 默认值。
- `PropertyBinder` 把作者名称解析成当前目录的 `PropertyRef{owner, property, key, native_slot}`。
  这是 D4a 的 **Catalog 局部引用**，必须与所属冻结目录一起使用；D4b 再增加模块实例和声明
  槽。本批不把密集 ID 当作跨图/持久身份，也不宣称参数/常量或完整 TypedModuleIR 已执行。
- 位置、具名和属性 modifier 共用写入集合；一个 canonical 槽只能由一个作者值写入。
  默认值只补未赋值属性，显式 spacing 不再与隐式 spacing 产生两条赋值。
  `.clip()` 的默认 true 来自 descriptor，可在可信注册贡献中更换，不按 `clip` 名称分支。
- Image 必需 source、Progress 的 `value` 范围 0..1、Slider domain/role 等来源限制移入注册元数据。
  required/bounds 必须属于该类型；继承保留 required，子类型只能收紧继承范围。非法默认值、
  不合法来源能力、重复 enum、原生槽与存储类型冲突在 Freeze 阶段拒绝。
  原生槽的来源/动画能力不能超出实际 SDK 实现，失效标志不能删掉该槽必需的 Layout/Paint/Composite 位；
  约束来自同一份原生注册定义，增加底层能力须同步其实际实现。
- 普通值、state 值及 transition 属性目标复用 binder。state/transition/gesture 的声明参数解析、
  条件/easing 名称和 Contour/recipe 域派发仍待 D4c，尚未变为通用注册 handler。
- `PreparedNode → Blueprint → Scene::Node` 保留共享 `NodePropertyContract` 与 CatalogLease。
  同次 Prepare 中相同 TypeId 共用契约；契约预解析 native slot 指针及范围，不在每帧按作者名称查找。
  RetainedBytes 计入本次准备拥有的共享节点契约估算；共享目录全部堆占用不作为逐组件独占内存重复计算。
- Scene 安装、SetProperty/SetBinding、state/theme 值、事务与主题重建继续使用该节点契约。
  多目标 Model 先检查全部目标，再应用更新；单个目标越界或类型不符时整组拒绝。
  事务比较包含目录与 TypeId，防止保留节点时丢失新目录约束。无契约的 C++ 手工 Blueprint
  使用当前标准目录；这不是旧 DSL/旧版本回退。
- Catalog 内容摘要覆盖来源能力、modifier 默认值、required 与 bounds，模块 lock 因契约变化失效；
  ResourceId 仍不是可持久化资源身份，稳定资源来源与引用由 D6 实现。

注册范围示例（可信 SDK/C++ 注册贡献，并非已经启用的作者 DSL）：

```cpp
CatalogBuilder builder;
RegisterStandardDsl(builder);
builder.AddModule({ModuleId{"Example.Controls"}, {ModuleId{"Prism.Core"}}});
TypeDescriptor meter;
meter.key = {ModuleId{"Example.Controls"}, StableSymbolId{1}};
meter.name = "CompactMeter";
meter.kind = Kind::Progress;
meter.properties = {NativePropertyKey(DslProperty::Value),
                    NativePropertyKey(DslProperty::Width)};
meter.required_properties = {NativePropertyKey(DslProperty::Value)};
meter.bounds = {{NativePropertyKey(DslProperty::Value), 0.0, 1.0}};
builder.AddType(meter);
const auto catalog = builder.Freeze();
const auto prepared = PrepareComponent("CompactMeter(value:$level,width:96)", {}, catalog);
Scene scene(LinkComponent(prepared), ShapeTextForApplication);
scene.SetBinding("level", 0.75); // 接受。
scene.SetBinding("level", 1.50); // 拒绝；仍保持 0.75。
```

`builder` 须先注册标准模块，并声明 Example.Controls 对 Prism.Core 的依赖。
例中 ShapeTextForApplication 为应用提供的具名排版实现。第三方普通 DSL 作者不持有
Scene 或 native slot；正式多模块作者入口由 D4b/D5/D7 继续接入。

### D4a 验证记录

- WSL GCC 14 ARM64 全量构建通过，记录 **230 个 ELF**；Pi 同一冻结快照 **25/25**。
- 覆盖 PropertyRef、130 个公开属性、同槽重复、来源/模型类型、默认/必填/继承范围、
  位置/modifier/SourceSpan、目录摘要失效和原生能力边界；Scene 生命周期、绑定全目标预检、
  越界主题原子拒绝、注册属性名称的 state/transition，以及既有 D1–D3/DSL/AOT/控件回归。
- **43 个文件、23,507,910 字节**整轮前后完整核对，每项仅核对声明依赖。Pi 全部采样
  为历史 `0x50000`，当前标志零，没有绕过当前异常门禁。
- 首轮 21/25 的失败记录独立保留：两个新/旧用例的语法与统一诊断断言需要修正，
  Choice/Slider 的外部测试包误传 Checkbox fixture。改用各自 CTest fixture 后重跑全部 25 项，
  不拼接上一轮通过项。首轮全量构建同样已完成，不把编译通过当原生结果。
- WSL 全量构建与 Pi 冻结包测试并行。规范检查与 git diff --check 通过；生产文件最大 711 行。
  本批没有切换正式桌面/Host，不作为 GPU、Wayland、视觉或 FPS 验收，不增加版本号。

报告：`/home/ss/build/prism/validation/dsl-property-d1a523f5dfc3cf40-20261009T073130Z/REPORT.md`。
冻结源码指纹：`d1a523f5dfc3cf4017e71549e6c669510ca333d5cf7aef05a0a5406ea26e833a`。
此状态在完成验证后补记；非 Markdown 输入再次逐项核对，保持与验证输入一致。

下一步 **D4b**：以 D3 词法作用域/模块身份为入口，完成 scalar/enum、声明签名、参数/常量、
显式 model 槽与 TypedModuleIR；使用 D4a 的 ValueContract/PropertyRef，不重新堆一份属性规则。
D4c 再迁移扩展/域 handler，D5 实例化可复用组件，D7 接通正式 Host/主题/动效/全部作者入口。


## 10. D4b：声明、值类型与不可变模块 IR

状态：已完成，原生验收记录见本节末尾。D4b 消费 D3 `ResolvedModuleGraph`，调用
`BindModule(graph, stop, limits)`，输出 `shared_ptr<const TypedModuleIR>`。生产 Host
接入留 D7；组件展开、children 投影和实际参数代入留 D5。本批不修改版本号。

### 注册目录

`ValueTypeDescriptor` 注册稳定 `ValueTypeKey`、公开名称、`ValueContract`、Scalar/Nodes
角色和枚举成员。`CatalogBuilder::AddValueType` 与 Freeze 校验模块、命名冲突、成员
唯一性/类型/范围、枚举默认值及属性的类型依赖；同一模块中值类型不能与控件同名。
`PropertyDescriptor::value_type` 引用该目录，继续使用 D4a 的属性来源、范围与 native
能力约束。目录内容摘要计入值类型、枚举与属性引用，局部 ID/注册先后不作为持久身份。

Core 当前注册 Number、Boolean、String、Color、Action 和 Nodes。String/Action 存储为
字符串；Nodes 是编译期结构角色，仅支持 `[]` 签名默认值，D5 再实现列表/内容投影。
现有原生枚举从同一属性注册记录建立目录，如 `Core.Align.center`、`Core.Justify.center`；
带连字符的原生字符串注册为 camelCase 成员，例如 `Core.Icon.wifiOff` 的值仍为
`"wifi-off"`。这是可信 SDK 注册贡献，通用 resolver/binder 不推断成员拼写。

### 作用域、参数和 Host model

```prism
// Main.prism
import Prism.Core as Core;
import Prism.Controls as UI;
import "./Panel.prism" as Local;
const Width: Core.Number = Local.Gap;
export document Main(title: Core.String = "Notes", progress: Core.Number) {
    UI.HStack(align: Core.Align.center) {
        Local.Panel($title, width: Width)
        UI.Text($title)
        UI.Progress(value: $progress)
    }
}
```

```prism
// Panel.prism
import Prism.Core as Core;
import Prism.Controls as UI;
export const Gap: Core.Number = 16;
export component Panel(title: Core.String, width: Core.Number = Gap) {
    UI.Text($title, width: $width)
}
```

- document 的参数是显式 Host model 槽；只能为 scalar/enum，无默认值时为必需输入。
  Host 槽实际安装及更新留 D7，不因生成 IR 就宣称后台绑定已接入。
- component 参数只引用自身签名；调用者 model 作为 `ModelSlotRef` 传入参数，不隐式
  捕获跨作用域 `$title`。禁止参数/model 遮蔽文件声明或 import 别名。
- 常量和默认值只绑定字面量、纯常量/枚举引用与空 Nodes。前向常量引用允许，循环
  明确失败；不能引用 model、参数、Theme token 或实例调用。枚举按注册类型身份校验，
  不把两个不同枚举的同名成员视为同一种值。对应字符串字面量仍须属于目标成员集合。
- 位置/具名参数规范化为签名索引，重复、缺失、未知参数及类型不符明确失败；缺失
  参数使用声明的默认值，源码常量仍保留声明身份。控件参数/modifier 复用 canonical
  `PropertyRef`，不新增控件名称判断。

### 发布 IR 与下一层约束

`DeclarationRef` = ModuleId + 本 IR 的 SourceId/DeclarationId。IR 保留 SourceLease
及来源摘要、目录租约/摘要、compiler digest 和 target capabilities；不持有 AST、可变
ModuleGraph、SourceProvider、Scene 或 live GPU 对象。调用节点以 TypeKey 或
DeclarationRef 记录目标。表达式保留 PropertyValue、ParameterRef、ModelSlotRef、
ConstantRef、EnumValueRef、BoundThemeValue 或 EmptyNodes；读方不重新搜索名称。

参数引用的存储类型/枚举身份在 D4b 校验。实际参数值代入和 target 的范围、来源及
组件级 bounds 复核是 D5 的强制门槛；例如 Number 参数传给 Progress，不代表任意
Number 值都能通过最终 0..1 校验。默认属性/常量字面值已复用 D4a 校验。Theme token
延后链接，禁止在渲染线程查目录或求值。IR 是编译中间结果，不等同于可安装 Scene。

绑定预算上限为 4096 声明、32768 节点、65536 表达式/签名项、64 深度、8 MiB 字符串
载荷；常量与默认值复制同样计费，调用 DAG 使用实际最长路径校验深度，循环拒绝。
取消点覆盖签名、默认值、节点与调用图。诊断保留失败文件 URI 与 SourceSpan。

state/transition/gesture、Contour/Attachment 和域声明仍待 D4c；当前遇到未接入的
扩展明确失败，不静默忽略。Core.Nodes 的 children 投影、组件上的 modifier 与节点列表
展开留 D5。资源导入留 D6；正式 Host/主题/动效/工具入口的迁移留 D7。单根 Prepare
遇到带 model 参数的 document 明确要求模块绑定，不丢弃签名。

### 验收范围

新增 `dsl_value_catalog_test`、`dsl_typed_module_test`，覆盖注册目录/摘要/内容锁、
跨文件/模块签名、参数与 model 隔离、常量/调用循环、枚举身份、默认值复制预算、
诊断与取消、释放原 ModuleGraph 后仍可读的 IR。相关 D1–D4a、Scene、控件、主题
原生回归与 WSL 全量交叉构建分别记录；本批不声称 Wayland/V3D/视觉性能已经验收。


### D4b 验证记录（2026-10-09）

- WSL GCC 14 ARM64 全量构建通过，记录 **232 个 ELF**；Pi 冻结快照原生 **27/27**。
- 新增目录与 TypedModuleIR 测试覆盖值类型/枚举注册、属性依赖、目录摘要与 lock、
  跨文件/模块参数、显式 model、私有作用域、前向常量、调用/常量循环、枚举身份、
  默认值复制计费、最长调用路径、取消/SourceSpan、释放解析图后的 IR 生命周期。
- D1–D4a、Scene/Input、准备/加载、Contour、Checkbox/Choice/Slider、主题和动效相关
  原生子集全部通过。不是整个项目 CTest、Wayland/V3D、视觉或 FPS 验收。
- **45 个文件、26,804,078 字节**整轮前后全量核对一致；各项前仅核对自己的声明依赖。
  Pi 全部采样为历史 0x50000、当前 flags=0；保留当前异常门禁，不使用 Pi 旧源码或缓存。
- WSL 全量构建与 Pi 冻结包测试并行；风格/goto/800 行和 git diff --check 通过。
  新测试留在 tests，生产头/源最大 711 行，未切换正式服务/会话，不增加版本号。
- 首次交叉编译的新测试引用了不存在的 Color 槽，修正为真实 Foreground，补齐测试模块
  的显式依赖后重新构建；失败日志保留在 `../dsl-typed-tooling/focused-build-initial-failed.log`。
  最终同一快照单独跑完整 27 项，不拼接旧结果。

报告：`/home/ss/build/prism/validation/dsl-typed-fa0e9c71dc823adc-20261009T080451Z/REPORT.md`。
冻结指纹：`fa0e9c71dc823adc896d75da74b372760d854c74495581bac8fde504b0a477ff`。
验证后只补记 Markdown 状态，并逐项核对非 Markdown 输入；不把后续文档指纹冒称为构建指纹。

下一步 **D4c**：为扩展与域注册 schema/具名策略，将 state/transition/gesture 与
Contour/Attachment、Loading/Theme/Motion 的声明绑定接入统一槽。D5 随后完成参数
代入、模板展开与 children 投影，D7 再切换 Host 和全部生产作者入口。


## 11. D4c：注册扩展与域，分批执行

D4c 处理当前三个独立层次。三个批次全部完成后才标记 D4c 完成；正式 Host/工具/包
统一入口仍由 D7 切换，原有版本值不递增，不建立历史 schema 或读取路径。

| 批次 | 本批目标 | 后续边界 |
| --- | --- | --- |
| D4c1 扩展注册 | state/transition/gesture 的 schema、角色字段、枚举语义映射与具名降低策略；Prepare 和模块 IR 共用 binder | 参数实际代入及最终 Visual/target 祖先校验在 D5 |
| D4c2 几何/附件 | Contour、路径命令及 attached-panel recipe 的注册 schema/typed 几何绑定，移除剩余中央几何名称分支 | 保留真实轮廓、输入/clip/effect 与槽挂载约束 |
| D4c3 域绑定 | Loading/Theme/Motion 域描述符、类型化声明与具名 handler | D7 统一生产入口，D6 资源导入先完成其来源/句柄边界 |

### D4c1 当前接口（已完成）

`ExtensionDescriptor` 保存稳定 ExtensionKey、公开名称、当前 ExtensionStrategy、
允许原语 kinds 及字段列表。`ExtensionFieldDescriptor` 保存作者名称、语义 role、
ValueContract、可选注册值类型、required/integer；字段名称只在注册贡献和通用目录查找
中出现，binder 不按 when/threshold 等字符串逐项判断。

当前策略是 State、Transition、Gesture，代表真实已实现的降低行为。新增别名或收紧
能力由注册贡献完成；新增运行行为仍须实现具名策略与消费方，不能靠注册虚构能力。
Freeze 校验完整角色集合、重复名字/身份、模块依赖、原生 kind/来源/范围能力、必要默认值
及枚举语义映射。可信 native 描述符与标准 SDK 使用同一份记录，避免两套约束漂移。

Core 注册 StateCondition、StateScope、Easing。`EnumMemberDescriptor::semantic_code`
将注册成员值映射到当前运行时枚举；映射是编译语义身份，不是版本号。code=0 同样是
有效映射；缺失映射、无效 condition/easing/scope 在 Freeze 失败。目录摘要记录成员
映射和整个扩展 schema，字段/注册先后顺序不影响摘要。

`ExtensionBinder` 同步绑定 schema 参数、默认值、分支互斥、state property payload 和
transition 的 canonical PropertyRef。ExtensionValueResolver 是编译期具名服务：Prepare
只接受元数据字面量，模块 binder 可解析强类型常量/限定 enum；此服务不存到 Scene 或
渲染包，不使用存储 lambda，也不在每帧查注册目录。

当前 Prepare 路径已改为目录查询与 typed 策略派发，删除 state/transition/gesture 的
名称分支、手动字段获取与条件/easing 名称判断。运行时仍消费同一 StateRule、
TransitionSpec、GestureSpec，保留时间求值、输入与主题原子更新语义。

### 作者语法与模块作用域

```prism
import Prism.Core as Core;
import Prism.Controls as UI;
const Duration: Core.Number = 160;
component Handle(scale: Core.Number = 1.15) {
    UI.Visual(scaleX: 1)
        .UI.state(when: Core.StateCondition.hovered,
                  scope: Core.StateScope.target, scaleX: $scale)
        .UI.transition(property: "scaleX", durationMs: Duration,
                       easing: Core.Easing.easeOutCubic)
}
export document Main {
    UI.InteractionTarget {
        Handle()
    }.UI.gesture(action: "shell.handle", threshold: 6)
}
```

限定扩展通过文件 import alias 的 native 模块导出解析；无前缀 `.state(...)` 只在当前
文件实际导入的模块内查找唯一同名扩展。不同模块的同名贡献要求显式限定，不扫描全局
未知插件、不隐式加载模块；单根 Prepare 仍按自己持有的冻结目录查唯一名称。

模块 IR 新增 TypedExtension：保留 ExtensionKey、SourceSpan、typed state properties、
带 PropertyRef 的 transition 与 GestureSpec，发布结果不含 SyntaxArgument 指针。
StatePropertyInput 的借用指针仅在当前同步编译调用内使用。

扩展元数据（condition/scope/duration/easing/motion/action/threshold/transition property）
必须静态可求值；不能绑定 live model。state 属性可保留参数/常量/Theme 引用，但不能
直接绑定 Host model，现有 Scene 不支持这个语义；D5 代入参数后须再次检查来源、范围
和组件 bounds，拒绝经参数绕过的 live model。模板的 Visual/最近 InteractionTarget
祖先关系在完整展开后验证，不能在孤立模板上猜测调用者布局。

两条编译路径共用 canonical 写入声明：同 condition/slot 重复、focus 与其他条件
冲突、重复 transition/gesture 明确失败，不能通过扩展别名避开规则。threshold 默认
6、0..1024；duration 为 0..10000 的整数；gesture action 1..128 字节；transition
只允许 motion 或 duration/easing 两种互斥形式。原生能力不由作者字符串决定。

### 验收范围

`dsl_extension_test` 覆盖扩展/字段/枚举改名且不改 parser、模块限定导出/歧义、
目录摘要与 lock、Prepare/Link/模块 IR、默认值、字段范围/来源/身份/语义映射和能力越界、
canonical 冲突与 SourceSpan。现有 Scene state/transition/gesture、输入及 D1–D4b 原生
子集回归；WSL 全量构建与 Pi 冻结包并行。当前不是 D4c2/3 或 D5/D7 已完成。


### D4c1 验证记录（2026-10-09）

- WSL GCC 14 ARM64 全量构建通过，记录 **233 个 ELF**；Pi 新冻结包同轮原生 **29/29**。
- 扩展/字段/枚举改名、限定导出与歧义、schema 能力边界、必要默认值、枚举语义歧义、
  canonical 重复写入、模块 IR 独立生命周期、摘要/lock、诊断及已有状态/过渡/手势通过。
  D1–D4b、Scene/Input、DSL/AOT、加载、轮廓、控件、主题与动效相关原生子集通过。
- **47 个文件、31,645,886 字节**整轮前后核对一致；各项前仅核对该项声明依赖。
  Pi 所有采样 current_flags=0，仅保留历史 0x50000；未使用旧 Pi 源码或构建缓存。
- Pi 冻结包测试与 WSL 全量构建并行；风格、goto、800 行与 git diff --check 通过。
  测试留在 tests，无版本递增；正式桌面/服务不切换。本轮不是全项目 CTest、Wayland/V3D、
  视觉、GPU 或 FPS 验收。
- 首轮 **28/29**：新增 schema 拒绝用例暴露 Freeze 未限制字符串字段的 integer 标记及
  删除必要默认值；已补齐检查。首轮原始包/结果/日志保留于 `/home/ss/build/prism/validation/dsl-extension-8d0a027f2217eff9-20261009T084102Z`，
  成功轮使用新指纹独立重跑完整 29 项，不拼接不同快照的成功结果。

报告：`/home/ss/build/prism/validation/dsl-extension-a3329d7261058320-20261009T084957Z/REPORT.md`。
冻结指纹：`a3329d7261058320392cddb18cb3d6d91097804c19af69ee91ec55fc0f8c7239`。
验证后仅补记 Markdown 状态，非 Markdown 输入逐项核对一致。文档更新会改变整体源码
指纹，下一轮构建/部署需重新记录，不沿用本轮 manifest 声称与后续文档完全匹配。

下一步 **D4c2**：注册 Contour、路径命令及 attached-panel recipe，接入共享 typed 几何
绑定并移除中央名称分支，保留轮廓/clip/effect/input 和槽挂载约束。D4c3 接域，D5 再完成
组件代入/展开；当前不把 D4c 整体或 Host 模块生产入口标记完成。


## 12. D4c2：注册几何与附件 recipe

状态：已完成；验收记录见本节末尾。当前只维护一个开发契约，不新增版本值。

### 注册和共享绑定

- GeometryDescriptor 保存 GeometryKey、作者名称、具名 GeometryStrategy、接收者 kinds、
  字段 schema 与可选 recipe 身份集合。策略为 Contour/Move/Line/Cubic/AttachedPanel，
  对应实际 native 降低实现；名称、字段名及 enum 成员名不作为中央行为 dispatcher。
- GeometryFieldDescriptor 保存 name、role、ValueContract、可选 ValueTypeKey 和 required。
  空间、fallback、颈部样式通过注册 enum 的 semantic_code 映射；0 是有效映射。
- Freeze 验证模块依赖、导出名/身份/字段重复、完整角色集合、原生来源/范围/接收者能力、
  必要默认值和枚举映射。Contour 的 recipe 集合只引用已注册 AttachedPanel，拒绝缺失、
  同名歧义、重复以及 recipe 字段与 selector 名称碰撞。注册不能虚构新运行行为。
- GeometryBinder 与具名同步 GeometryValueResolver 共用于 Prepare 和 BindModule；
  字段名只用于目录匹配，处理过程按 field role 和 strategy。删除独立的 dsl_contour.cpp、
  dsl_contour_recipe.cpp 及其私有接口，不保留第二条几何名称分支。
- Prepare 用持有目录中的唯一名字；模块作者用实际 import alias 限定几何及命令。
  目录加入 native Geometry 导出、typed lock 和内容摘要，字段/注册顺序不影响摘要。

### 模块作者示例

```prism
import Prism.Core as C;
import Prism.Controls as UI;
const End: C.Number = 80;
export document Main {
    UI.VStack {
        UI.Button("Shape") {
            UI.Contour(space: C.ContourSpace.local) {
                UI.Move(x: 0, y: 0)
                UI.Line(x: End, y: 0)
                UI.Line(x: End, y: 64)
                UI.Line(x: 0, y: 64)
            }
        }
        UI.Popup("open", width: 160, height: 104) {
            UI.Contour(recipe: UI.attachedPanel, radius: "@panel_radius",
                       neckWidth: 24, neckHeight: 8,
                       fallback: C.ContourFallback.detached,
                       neckShape: C.PanelNeckShape.roundedTriangle)
        }
    }
}
```

recipe 字符串也可以引用该 Contour 描述符明确允许的唯一 recipe 名字，如
`recipe: "attachedPanel"`。限定身份必须属于同一允许集合，并遵守 selector 的值约束；
不会凭字符串查找或加载全局未知模块。附件字段来自被选择 recipe 的注册 schema。

### 语义和生命周期

几何是父节点的 metadata，不创建额外 Scene 节点；不允许独立根、修饰符或命令嵌套。
原本不允许视觉 children 的 Button 可以附几何，但不能借此增加普通 UI children。
同一父节点只允许一个 canonical 几何槽，无法通过几何别名重复写入。

静态路径只接受数值字面量或模块强类型常量，准备时一次性生成并验证规范 Contour；
坐标范围 +/-8192、一个初始 Move、最多 256 个线/曲线段，沿用曲线展开、量化和
简单闭合轮廓约束。路径暂不支持参数、live model、Theme 坐标或几何插值；需要这些
能力时必须另行定义 D5/动态几何行为，不通过隐式重编 AST 模拟。

附件数字允许字面量、模块常量或显式 @theme number；Space/Fallback/NeckShape 支持
限定 enum，recipe selector 支持注册身份。扩展几何数字类型必须是具有有效区间的
scalar，不接受数字 enum。字段默认值、类型身份和来源在共享绑定过程中校验。

TypedNode.geometry 持有 BoundGeometry：GeometryKey、可选 recipe key、SourceSpan、
规范 Contour 或拥有字符串的 AttachedPanelRecipe；不借用 SyntaxNode/Argument 指针。
整个解析图释放后 IR 仍独立可读。几何/命令计入模块节点、深度、表达式与字符串预算。

附件 recipe 将注册字段和值类型的有效数值范围保存为 ContourNumberBounds；Prepare、
Link、组合和 Scene 保留这份值 metadata。后续 Theme 数值求值再检查这些范围，失败
遵循原有事务回滚。注册范围不能因一次主题切换退化为宽松的 native 最大范围。

Contour/recipe 接收者、生成的 Slider/ScrollView Visual parts 以及 window material
约束共享校验；clip/input/effect/槽挂载使用同一规范轮廓。模块中的延后 material 参数
须在 D5 实际代入后再次校验，不把未实例化的 IR 当成可直接运行 Blueprint。
正式 Host/全部作者入口仍待 D7，Loading/Theme/Motion 域仍由 D4c3 接入。

### 验收范围

新增 dsl_geometry_test 验证几何/命令/recipe/字段/enum 改名、模块限定身份与允许集合、
默认值/来源/范围/角色/能力边界、canonical 重复、目录摘要/lock、IR 生命周期、预算，
以及收紧范围的主题切换回滚。已有 DSL contour/recipe、Scene contour、轮廓几何和
附件轮廓及 D1–D4c1 相关原生回归；测试留在 tests，不进入生产包。


### D4c2 验证记录（2026-10-09）

- WSL GCC 14 ARM64 全量构建通过，记录 **234 个 ELF**；Pi 最终冻结包同轮原生 **33/33**。
- 新增注册几何测试覆盖声明/命令/recipe/字段改名、模块限定/enum 身份、selector 值约束、
  canonical 重复、schema 越界/角色/默认/依赖/语义映射、目录摘要/lock、IR 生命周期、
  节点/深度预算与附件主题数值范围收紧后的事务回滚。相关 D1–D4c1、DSL/AOT、
  Scene/Input/控件/加载/主题/动效及 CPU Scene contour、Contour/Panel 契约回归通过。
- **51 个文件、46,019,358 字节**整轮前后全量核对一致；各项前仅核对自己的声明依赖。
  Pi 全部 current_flags=0，仅有历史 0x50000；使用 WSL 新构建，不读取旧 Pi 源码/缓存。
- Pi 冻结包原生测试与 WSL 全量构建并行；风格/goto/800 行和 git diff --check 通过。
  测试留在 tests，无版本递增/正式桌面服务切换；本轮不是全套 CTest、Wayland/V3D、
  视觉、GPU 或 FPS 验收。
- 初始新测试编译引用了不存在的 lock API 名称，已按真实 Create/Encode/Decode 接口
  修正；初始编译失败日志保留在 `../dsl-geometry-tooling/focused-build-initial.log`。
  限定 recipe key 与字符串选择都遵守 selector 的同一值约束，由独立用例验证。

报告：`/home/ss/build/prism/validation/dsl-geometry-a9adef5d26db29b1-20261009T092657Z/REPORT.md`。
冻结指纹：`a9adef5d26db29b102d9311762b499e1257ef3f1dba0b60d5844a4de2f84dba5`。
验证后只补记 Markdown 状态，非 Markdown 输入逐项核对一致。下一次构建/部署必须
重新记录源码指纹，不把文档更新后的指纹冒称为本轮编译指纹。

下一步 **D4c3**：Loading/Theme/Motion 域描述符、类型化声明与具名 handler；域接口
先接入注册编译层，D6 完成资源来源/句柄边界，D7 统一 Host/生产作者入口。D5 的组件
代入/children/最终上下文校验仍待实现；D4c 整体尚未完成。

## 13. D4c3：共享域绑定，按消费职责迁移

本批拆成三个可独立验证的步骤：D4c3a 建立域目录、不可变字段树与 Loading handler；
D4c3b 迁移 Theme（包含未选中 palette 校验与延后 token）；D4c3c 迁移 Motion。
三个域完成后才标记 D4c3 完成，生产包入口统一仍由 D7 完成。

### D4c3a 契约

- `DomainDescriptor` 注册稳定 key、声明名、具名 lowering strategy、字段角色、值契约、
  允许的子声明策略与 root 能力。名称只用于目录查找，handler 按语义角色工作。
- `DomainBinder` 在同步编译线程产生拥有自身字符串、标量、列表与 span 的字段树；
  不持有 AST 指针，不初始化 Scene/GPU，不读取文件，不执行业务模块。
- 字段允许静态字面量、强类型常量与注册枚举；Loading 不接受实时 model、组件参数、
  theme token。依赖枚举的字段按已绑定 selector 选择类型契约，例如 Binding 的 initial。
- 标准模块 `Prism.Loading` 导出 Interface/Binding/Component 和 Phase/BindingType；
  标准单文件入口使用相同描述符。允许注册别名及字段重命名，不引入中央名称分支。
- 模块中的 Loading 根只允许 document，不允许组件模板或 Host models；绑定后调用
  `LoadingDomainHandler` 检查 ID、相对路径、重复依赖、缺失依赖、循环和阶段关系。
- 内置 Interface 的作者语法为 `Interface(layout:"layout.prism")`，移除作者 `version`
  字段并同步迁移资源/工具/测试；当前输出 `LoadPlan.version=2` 原值保留。
  普通 visual 单组件入口仍是当前能力，不新增历史格式分支。
- 域目录参与内容摘要、native exports 和 lock 编解码/核对；字段、枚举语义、默认值、
  子声明能力变化必须使摘要变化。冻结拒绝缺字段、放宽 native 能力与跨类别名称冲突。
- Loading 的布局 Slot/模板最终展开继续由现有布局流程完成，D5/D7 再统一模块挂载。
  D4c3a 不声称 Theme/Motion 或正式 Host 已迁移。


### D4c3a 当前接口与作者示例（已完成）

`CatalogBuilder::AddDomain` 与 `FrozenCatalog::Domains/FindDomain/Identity` 提供域目录。
`DomainFieldDescriptor` 包含 role/contract/value_type、required、list/max_items，以及
selector/cases；dependent 字段先绑定 selector，再选择其静态存储/范围契约。字段顺序
无关，未知/位置/重复字段、缺必需字段、非法子声明和 modifier 在绑定阶段失败。

`DomainValueResolver` 是同步具名接口；`LiteralDomainValues` 与 `TypedModuleBinder`
分别提供单文件字面量与词法常量/枚举。`DomainBinder` 产生 `BoundDomainLease`，拥有
key、strategy、按 role 索引的标量/列表、enum semantic code、子树与 SourceSpan。
源值类型由描述符校验；Loading 的路径和 ID 仍由对应 handler 验证，不读取文件。
默认绑定预算为 32768 节点、65536 标量、64 层、8 MiB 值字节；标准 Interface 同时
保留语法节点上限对应的最多 8191 子声明，以及最多 128 个 component。

`LoadingDomainHandler::Lower` 返回没有绑定真实包根的 `LoadDefinition`，包含
layout_path、LoadUnit 和 LoadBinding；这是纯准备数据。模块 IR 的 `TypedDeclaration`
可以持有 domain/loading，域 document 不同时持有 visual root，也不允许 Host model。
`CompileLoadPlan` 在可信读取请求传入包根之后生成现有 LoadPlan，和模块绑定共享同一
binder/handler；可以传入自定义 catalog。普通 visual 单组件入口能力保持。

```prism
// Values.prism
import Prism.Core as Core;
export const Layout: Core.String = "layout.prism";
export const Initial: Core.Number = 0.25;
```

```prism
// Main.prism：模块编译层已支持；生产 import 入口待 D7。
import Prism.Loading as Load;
import "./Values.prism" as Values;
export document Master {
    Load.Interface(layout: Values.Layout) {
        Load.Binding(name: "progress", type: Load.BindingType.Number,
                     initial: Values.Initial)
        Load.Component(id: "header", source: "ui/header.prism", phase: Load.Phase.Critical)
        Load.Component(id: "details", source: "ui/details.prism", phase: Load.Phase.Deferred,
                       after: ["header"])
    }
}
```

单文件生产/应用 starter 已使用 `Interface(layout:"layout.prism")`，不写作者 version；
内部 LoadPlan.version 保持 2，普通单组件保持其现有值。此次不增加版本或旧格式读取。
DSL/resources、Notepad/Music master、测试/probe、应用技能 starter 和当前示例已同步。
绑定结果不会执行 module work 或启动进程，Preview/Master 调度和稳定 Slot 未重写。

### D4c3a 验证记录（2026-10-09）

- WSL GCC14 ARM64 全量构建完成，**235 个 ELF**；Pi 新冻结包同轮原生 **37/37**。
- 新测试覆盖声明/字段改名、改变作者枚举值但保持语义、字段顺序、跨文件 const、
  enum 身份、dependent initial 类型、目录 schema/能力/语义映射、digest/lock、
  IR 释放解析图后的所有权、SourceSpan、预算与非法域根/入口上下文。
- D1–D4c2、Scene/控件/几何/输入、LoadPlan、并行 MasterLoadSession/LoadSession、
  ClientConfirmation、Theme/Motion 相关回归通过。加载测试临时目录遵循 TMPDIR。
- **55 个文件、63,573,030 字节**整轮前后全量核对一致，各项前只核对声明依赖。
  所有 Pi current_flags=0，历史值 0x50000；测试 core 禁用，原项目/桌面会话未改动。
- 首次新测试编译使用了不存在的错误枚举名，修正后日志保留；首轮原生 36/37 的
  测试预期混淆 InvalidEntry/InvalidSemantic，已拆开入口与域组件规则，在新包全量
  重跑本轮 37 项。原失败包及 REPORT 保留，未拼接旧轮通过项。
- Pi 原生验证和 WSL 全量构建并行，风格/800 行/goto、git diff --check 及技能静态
  验证通过。测试不进入生产包。本轮不是全套 CTest、Wayland/V3D、视觉或 FPS 验收。

报告：`/home/ss/build/prism/validation/dsl-loading-8017f654c6e65034-20261009T100516Z/REPORT.md`。
冻结指纹：`8017f654c6e65034d20f3cae69230bb0fa4a0c1b1751ae570f8919c09beb94fc`。
验证后只补记 Markdown，非 Markdown 输入逐项核对一致；下一轮须重新构建并记录
包含文档更新的指纹，不能把它当作本轮构建指纹。

下一步 **D4c3b Theme 域**：注册 Theme、Number/Color、Palette、Material、Layout、
Controls、Decoration 的字段与角色；具名 handler 保留 palette 全量校验、延后 token、
材质/布局/装饰跨引用与主题快照校验。移除作者 schemaVersion，同步资源/测试并保持
当前输出编号。随后 D4c3c 迁移 Motion；D6/D7 再统一资源与正式 Host/作者入口。

## 14. D4c3b：Theme 域迁移（已完成）

- 注册 `Prism.Theme` 的 Theme、Number/Color、Palette、Material、Layout、Controls、
  Decoration；字段按 role 与值契约绑定，positional 参数也映射到角色。Scheme、
  InputShape、DecorationState、DecorationShape 通过注册枚举语义编码降低。
- 共享 DomainBinder 将允许引用的数值/颜色 `@token` 转为拥有自身名称、范围与类型
  契约的引用值；Loading 仍只允许静态值。模块常量与 enum 身份继续由词法作用域解析。
- `ThemeDomainHandler` 保留未折叠的 bound tree，先校验 base 与每个 palette 的 token
  图，再按各自覆写结果校验完整外观。引用、数值范围、required 材质、布局/controls、
  三个装饰状态必须有效；未选中 palette 中的材质越界同样在准备阶段失败。
- 纯 `ThemeDefinition` 不读取 motion 文件，也不伪造 MotionSet。完整 ThemeSnapshot
  在实际 motion 匹配并通过 ValidateTheme 后产生。外观检查与 motion 检查复用契约，
  不通过临时切到旧 schema 绕过 validation。
- 作者 `schemaVersion` 删除，主题资源/示例/测试共同迁移，输出 schema_version=5
  保持现值；Theme 编译器不保留内部历史版本读取。既有 wire codec 的必要检查保留。
- CompileTheme/LoadTheme 与模块 IR 共用 binder/handler，安全包路径读取保留；模块
  Theme document 不接受 Host models 或组件参数。资源/import 正式入口仍由 D6/D7 统一。
- 本批测试放在 tests：目录能力收紧、声明/字段/枚举改名、跨文件常量、未选中 palette、
  循环/类型/范围/跨引用、拥有自身数据、budget、digest/lock 与当前输出 roundtrip。
  WSL 交叉构建，Pi 独立冻结包测试；正式桌面不自动替换。

### D4c3b 当前接口与范围

- `DomainDescriptor::positional` 有序映射到 field role；冻结要求与 native capability 一致，
  字段存放顺序不影响绑定，位置参数与命名参数重复指向同一 role 时明确拒绝。
- `BoundDomainField` 可拥有 `DomainTokenReference`，保留名称、有效范围和注册类型；
  只在 descriptor 允许 Theme source 的数值/颜色字段接受引用。引用同时计入共享 Binder
  和模块 IR 的表达式/字节预算，Loading 的纯静态能力不扩大。
- `ThemeDomainHandler::Lower` 返回拥有 bound tree/catalog/source origin 的 ThemeDefinition；
  base 与每个 palette 分别从未折叠的 token 图生成外观并校验。内部验证外观不可直接编码。
  `Compile` 关联实际 MotionSet、generation 与 scheme 后才返回完整 schema 5 快照。
- `ValidateThemeAppearance` 复用身份、配色、tokens/materials/layout/controls/decoration 校验；
  `ValidateTheme` 继续执行必要的 wire schema/MotionSet 检查。无假的 MotionSet 或降版本路径。
- `PrepareTheme`、`CompileTheme`、`LoadTheme` 和 `TypedDeclaration::theme` 共享同一 Binder/handler。
  包 ID/路径/大小检查保留；主题处理器不读文件、不调用 Scene、不持有 GPU/Host 资源。
- 四主题删除 schemaVersion，当前作者示例和应用 skill 引用同步更新。本批不迁移 MotionSet
  作者语法，不开启生产模块 import，不改变正式桌面服务或视觉资源的数值。

### D4c3b 验证记录（2026-10-09）

- WSL GCC14 ARM64 全量构建完成，**236 个 ELF**；Pi 新冻结包同轮相关原生 **39/39**。
- 新测试覆盖注册式声明/字段改名、不同枚举字符串与同一语义、定位参数/命名重复、
  跨文件 const、强 enum 身份、保留 token 引用和 IR 所有权、native 范围收紧及注册类型
  对引用的约束、budget、digest/lock、实际 MotionSet 的匹配与完整验证。
- 四主题 × light/dark 与当前输出 schema 5 roundtrip、未选中 palette 中的材质越界、
  引用环/类型/缺失、语义材质与布局装饰约束，以及主题协议、D1–D4c3a、相关 CPU Scene、
  控件、加载/confirmation 和 Motion 回归通过。未运行 WSL target ELF。
- **57 个文件、68,550,854 字节**整轮前后全量核对一致；每项前只核对声明依赖。
  所有 Pi current_flags=0，历史值 0x50000；测试 core 禁用、独立 RAM 部署，正式桌面
  服务、Pi 原项目、旧构建及备份未改变。
- 原生验证与 WSL 全量构建并行，风格/800 行/goto、git diff --check 和应用 skill
  静态验证通过。本轮不是全套 CTest、Wayland/V3D、视觉或 FPS 验收。

报告：`/home/ss/build/prism/validation/dsl-theme-d94874e9f2b4ccf5-20261009T103604Z/REPORT.md`。
冻结指纹：`d94874e9f2b4ccf54871f6942ed41df1d6018809997bc4c14fb661fcfca29819`。
验证后只补记 Markdown，非 Markdown 输入逐项核对一致；下一轮须重新构建并记录
包含文档更新的指纹，不能把它当作本轮构建指纹。

下一步 **D4c3c Motion 域**：将 MotionSet、Timing、Transition、TaskPresentation、PanelHidden、OwnerOpen、
PanelProjection 注册到共享域目录与 Binder；具名 handler 验证时序/几何关系并生成纯 motion
定义/当前 MotionSet。移除作者 version、同步资源与测试，现有输出和外部协议编号保持。
D6/D7 再统一可信资源解析与生产 Host/作者 import 入口。

## 15. D4c3c：Motion 域迁移（已完成）

- 注册 Prism.Motion 的 MotionSet、Timing、Transition、TaskPresentation、PanelHidden、
  OwnerOpen、PanelProjection，以及有身份和语义编码的 Easing。声明名、字段名与位置
  参数通过共享目录/Binder 读取，具名 handler 按 strategy/role 降低，不比较作者名称。
- Motion 的数值、名字、引用均为静态准备值，接受模块 const/enum，不接受 Host models、
  Theme token 或 modifier。durationMs 为 0..10000 的整数；姿态/投影按现有纯契约限制。
- 根最多128子声明，Timing/Transition各最多64；时序可前向引用，所有 Timing 都校验，
  包 ID、命名、重复、缺失引用以及结构角色完整性在提交前拒绝。
- TaskPresentation 是当前的可选显式能力块；声明后 PanelHidden/OwnerOpen/PanelProjection
  必须各出现一次，PanelHidden.opacity=0。无此块表示只配置时序，不表示历史格式。
  instant 仍只有零时长时序；prism/subtle 保留完整几何及投影参数。
- 纯 MotionDefinition 拥有 bound tree/catalog 和已验证 MotionSet。PrepareMotion、
  CompileMotion、LoadMotion 与 TypedDeclaration.motion 共用 Binder/MotionDomainHandler。
  处理器不读文件、创建 Scene/资源/GPU 句柄或启动业务；包读取保留根隔离/ID/大小检查，
  错误保留 source URI/span。生产 import/资源挂载入口仍由后续 D6/D7 统一。
- 删除作者 version，资源、示例与测试一起迁移，不保留按旧版本分支的 Motion parser；
  MotionSet 不新增编号，主题当前输出 schema5、现有时钟/运动与必要外部协议检查保持。
- 新测试覆盖别名/属性/枚举改名、注册契约收紧、跨文件 const、强 enum、IR 所有权、
  前向时序引用、完整性/范围/整数/预算、digest/lock、静态值边界及真实三包值回归。
  WSL交叉构建与Pi独立冻结RAM包相关原生测试并行，正式桌面不随本批替换。

### D4c3c 当前接口与验证记录（2026-10-09）

`MotionDefinition::Root/Value` 返回拥有自身数据的绑定根和已验证 MotionSet；
`MotionDomainHandler::Lower` 按 role/strategy 处理。Timing 先完整校验再关联 Transition，
保留前向引用；TaskPresentation 是显式可选能力块，声明时要求隐藏/正文/投影三角色齐全。
PrepareMotion/CompileMotion/LoadMotion 与 TypedDeclaration.motion 共用同一 Binder/handler。
单文件包读取保留根/ID/大小验证和实际文件 URI/span，handler 不读资源或创建 Scene。

- WSL GCC14 ARM64 全量构建完成，**237 个 ELF**；Pi 新冻结包同轮相关原生 **44/44**。
- 新测试覆盖声明/字段/枚举改名、注册能力收紧、跨文件 const、强 enum 身份、
  定位与命名重复、IR 释放解析图后的所有权、前向引用与未使用 Timing 校验、
  整数/范围/容量/角色完整性、取消和预算、错误 URI/span、digest/lock 与三包参数。
- D1–D4c3b、Theme/Motion 协议、相关 CPU Scene/控件/加载/confirmation 回归以及
  task_motion、客户端任务开合/呈现/只读绘制回归通过。WSL 未执行 target ELF。
- **62 个文件、104,821,642 字节**整轮前后全量核对一致；每项前只核对声明依赖。
  所有 Pi current_flags=0，历史值0x50000；独立RAM测试、core禁用，原项目/会话/
  旧构建与备份未改动。
- Pi 原生与 WSL 全量构建并行；代码风格/800行/goto、git diff --check、应用 skill
  静态验证通过。本轮不是完整CTest、Wayland/V3D、视觉或FPS验收。

报告：`/home/ss/build/prism/validation/dsl-motion-d89e55ab7b2454b7-20261009T111442Z/REPORT.md`。
冻结指纹：`d89e55ab7b2454b79349eef1fb899ae8b76c1740c585b820c79c8a1b13d88240`。
验证后只补记Markdown，非Markdown输入逐项核对一致。下一轮需要重新构建并记录
包含文档更新的指纹，不能把当前文档指纹视为本轮构建指纹。

**D4统一语义绑定阶段已完成。下一步D5组件展开**：从TypedModuleIR中展开跨文件/模块的
组件、参数/默认值与children；将参数/模型引用绑定到有身份的实例槽，生成可执行当前
Blueprint。每个实例的节点/状态/交互身份必须隔离；递归/深度/节点/字节预算、源码顺序
和错误来源要保持明确。实现后再进入D6资源来源，D7统一正式Host/作者入口，D8实机收束。

## 16. D5 分批实现：可复用组件展开（2026-10-09）

D5a 首先实现纯 CPU 的 typed 展开；D5b 随后接 PreparedComponent/Blueprint 与 owner
模型槽校验、原生 label 降低和最终控件树校验。D5a 的输出不可直接安装到 Scene，
正式 Host/作者入口的多模块切换仍由 D7 执行。

### D5a 当前接口（已实现）

- `ExpandComponent(TypedModuleLease, DeclarationRef, stop_token, limits)` 只接受视觉 document，
  返回拥有 IR/catalog/source leases 的不可变 `ExpandedComponent`。调用按 DeclarationRef
  展开，基础节点按 TypeKey 处理，不重建作者 AST，不比较控件名称。
- `Core.Content` 是目录注册的 `TypeLowering::Content`，绑定一个 positional Nodes 值；
  它只在编译期投影，不新增 Scene Kind。其 value type、lowering 与约束进入 catalog 摘要。
  新注册的不同名字使用同一能力；单根 PrepareComponent 明确拒绝未展开的 Content。
- component 最多一个 Nodes 参数。调用点的子块供应该参数，包括显式空 `{}`；
  同时写 Nodes 参数和子块按重复输入拒绝。`[]`/空 const 可作为默认值，非空 Nodes
  列表接受 node/component calls；带 modifier/子块的内容使用调用点 child block。
- 参数由词法 declaration/索引解析；传入的 Nodes 保存调用方环境，转发不会捕获
  被调用组件的同名参数。每次 Content 投影具有独立实例身份，重复投影不共享节点。
- ExpandedNodeId 与 ComponentInstanceId 是本次结果内按源码展开顺序生成的局部身份，
  不等于 live Scene NodeId，不跨更新/入口持久化。实例记录父关系、声明、调用位置和
  最终节点路径；SourceSpan 保留作者来源，错误附实例链。
- 标量参数代入后重新验证注册值类型和目标属性来源、范围、强 enum、required，以及
  state/Visual/interaction 祖先、几何材质组合和最多8效果区。模型保留 ModelSlotRef，
  有默认值时在编译期复核。实例保留全部标量参数义务，包括最终未使用的模型参数。
  无默认值的模型实际数值与后续更新由 D5b 安装/更新阶段验证，不能宣称已动态校验。
- 默认限制：8192输出节点、8192组件/投影实例、65536展开步骤和表达式、64层、
  8MiB复制文字与8MiB逻辑输出载荷。载荷计费包含结构、路径、字符串及几何点，
  不是 allocator/RSS 精确计量；共享 IR/source 的读取预算由 D1–D4 所有者承担。
  原生生成 label 与最终 Blueprint 节点会在 D5b 额外计费，模板共享不豁免展开预算。
- 当前不执行 IO、业务、计时器、线程创建、Skia/Wayland/资源链接或 live Scene 更新。
  组件调用 modifier 仍明确拒绝；过渡/手势元数据保留，state 的参数实际值重新校验。

验证覆盖跨文件/模块、多实例、默认/必需/转发/列表 children、同名词法参数、重复投影、
有限嵌套、注册 Content 改名、IR 所有权、参数复核、实例顺序、祖先/材质约束、取消及预算。
WSL ARM64 构建与 Pi 独立 RAM 原生子集并行；不替换正式桌面，不以编译声称视觉通过。

Core.Number/Core.Color 的注册值契约允许 Theme 作为组件实参来源，仍在最终属性处按
该属性是否允许 Theme 再校验。const/default 继续只接受纯常量，不因值类型开放 Theme
而允许动态默认值。投影环境共享不可变参数表，不为每次投影复制整份调用参数。


### D5a 示例：文件复用与调用方 children

```prism
// Panel.prism
import Prism.Core as Core;
import Prism.Controls as UI;
export component Panel(title: Core.String, children: Core.Nodes = []) {
    UI.Card {
        UI.Text($title)
        Core.Content($children)
    }
}
```

```prism
// Main.prism
import Prism.Core as Core;
import Prism.Controls as UI;
import "./Panel.prism" as Local;
export document Main(title: Core.String = "Notes") {
    UI.VStack {
        Local.Panel("Primary") { UI.Text($title) }
        Local.Panel("Secondary", children: [UI.Text("Independent")])
    }
}
```

此示例当前通过 ResolveModules → BindModule → ExpandComponent 的纯编译入口使用；
正式包/Host 的 master.prism 入口尚待 D7，不能直接把示例替换进现有生产包。
主文档的 `$title` 在投影后仍是该文档的 ModelSlotRef；Local.Panel 的同名参数不捕获它。

### D5a 验证记录（2026-10-09）

- WSL GCC14 ARM64 全量构建完成，**238 个 ELF**；Pi 独立冻结 RAM 包相关原生 **45/45**，
  无信号/超时。WSL 未执行 ARM target ELF；D5a 输出仍不是可直接安装的 Blueprint。
- 新测试实际执行跨文件与源码模块导出、常量/默认/必需参数、列表/子块/空/转发 children、
  同名词法作用域、重复投影、有限同组件嵌套、注册改名与非法 descriptor、所有权/确定顺序、
  参数范围/来源/模型默认值、状态祖先/几何材质、取消/节点/实例/步骤/表达式/深度/字节预算。
- D1–D4、相关 CPU Scene/主题/任务/控件/加载回归通过。**63 文件、106,955,434 字节**在
  整轮前后全量核对一致，逐项前只核对声明依赖。正式桌面/原项目/旧缓存/备份未改动。
- 本轮初次电源门禁读到 `0x50005`，未开始部署/测试。用户明确回复“不管告警位，继续”后，
  本批私有 RAM runner 显式记录 `power_acknowledged=true`；全局工具默认门禁未改。
  逐项 current_flags 为 [0]，读数完整保存，不据成功结果声称供电恢复稳定或无文件损伤风险。
- 一次新增测试方法误插入 raw DSL fixture 的编译错误已修正；失败构建日志保留。
  首次重传未给 SSH 提供 archive stdin，和一次 WSL SSH 桥接超时均发生在测试前；
  原失败目录/日志保留，新冻结目录完整验 hash 后运行。传输错误不归因于硬件或代码损坏。
- 已尝试并行 WSL 全量构建与 Pi 验证；本轮原生执行因门禁和传输重试推迟至全量构建后。
  代码风格/800行/goto 与 git diff --check 通过。本轮不是完整 CTest、Wayland/GPU、视觉或 FPS 验收。

报告：`/home/ss/build/prism/validation/dsl-expansion-2ba6e8aa44a20877-20261009T122616Z/REPORT.md`。
冻结指纹：`2ba6e8aa44a20877175e2036260c00b029e714247df4353b8ae699f64d520ecd`。
验证后只补记 Markdown，非 Markdown 输入逐项一致；后续部署需重新构建以绑定文档指纹。

**下一步 D5b**：将已展开的类型化树降低成 PreparedComponent，保留实例/来源映射和模型
槽/参数约束，接 owner 安装/更新验证；统一原生 label 与 tooltip/choice/slider/scroll 最终树
校验和节点预算，再接现有 LinkComponent/资源 owner。D6 来源/资源、D7 正式入口与 D8
实体屏收束继续按顺序实施，不在 D5a 把 CPU 展开等同于运行时绑定或视觉完成。

## 17. D5b：类型化树准备与运行时模型契约（已实现）

本步新增 `PrepareExpandedComponent`，只消费 ExpandedComponent 的身份和绑定结果；不再解析
作者控件名或重新解析源码。输出拥有 AST-free 的 PreparedComponent；LinkComponent 仍只在
资源 owner 侧把 URI 转为资源 ID。统一的原生 label 降低同时供单文件准备入口和模块入口使用。
自动 label 计入最终 8192 节点/64 深度上限；准备结果自身（含模型约束和来源表）有 8 MiB
retained-byte 上限，可以收紧。取消在节点、参数、来源/实例遍历和返回前检查。

模型声明的默认值、必填性、注册值类型/枚举、组件参数逐层收窄，以及原始目标属性约束
在降低后仍然保留，含未使用参数和转移到 label 的属性。模型名仅在这个编译边界由
ModelSlotRef 转为 entry 声明的名称。Scene 不读取模块图/AST，不识别 DSL 控件名称。

`Scene` / `SceneConstruction` 接受 `initial_models`，在节点属性、编辑器及最终控件树校验前
安装默认值和实际值。必填槽缺失、类型/枚举/范围错误使整个候选构造失败。后续 SetBinding、
Preflight、区域候选和 ApplyTheme 复用同一套运行时约束；未投影到像素的模型变更只更新模型
状态及事务修订，不触发无关绘制。共享的模型名仍属于既有 Host 全局模型命名空间：首个声明
提供缺失初值，后续声明约束取交集；独立区域须使用明确的模型名，当前不引入模型作用域语法。
外部异步区域候选的构造方必须传入完整当前模型值及本次更新值，不能用默认值覆盖已安装状态。

来源表只保留 URI、SourceId、实例父链/角色/调用位置/路径和节点的源范围、展开 ID；生成 label
标记 generated 并回指所属展开节点。Prepared/Blueprint/Scene 持有值数据，不延长模块 IR 或
原始源码生命周期。内存统计计入这些共享数据，组合时按地址去重。

最终静态 tooltip 检查复用现有准备器；choice、slider、scroll、popup、tooltip 的动态最终树
检查统一由 Scene 在模型初值就绪后执行，不新增一套与 owner 分叉的控件规则。模块组件调用
不支持额外 modifier；调用者通过显式参数控制组件公开属性，原生节点仍使用注册扩展。
D6 资源 authority/相对来源解析、D7 正式 Host 入口与 D8 显示器视觉验收尚未接入。


### D5b 调用链与初值示例

```cpp
const auto expanded = ExpandComponent(module, entry);
const auto prepared = PrepareExpandedComponent(expanded);
// ResolveImageResource 是资源 owner 上的具名同步解析函数。
auto blueprint = LinkComponent(prepared, ResolveImageResource);
SceneConstruction construction(std::move(blueprint), ShapeTextResource, font, theme,
                               {{"title", std::string("Notes")}, {"progress", 0.5}});
// 由现有 owner work turn 逐批 Advance；Ready 后 TakeScene，再 PrepareDetached。
```

- initial_models 是 entry 模型名到 PropertyValue 的映射；声明默认值只填补缺失值，必填槽
  不允许静默跳过。未使用的槽/组件参数也保留校验，错误不会延迟到第一次绘制。
- 类型化输出不保留 ExpandedComponent/TypedModuleIR；`component_trace` 在每个文档根上保留
  来源/实例映射，子节点 origin 在该表内解释。生成 label 回指原展开节点。
- 当前编译入口使用 entry 声明名作为 PreparedComponent 的 component_id；接入现有 Interface
  组合时 unit id 须与该身份一致。D7 再统一正式 Host 的入口请求与包内组件身份。
- 关键组件组合器现在复制 property_contract/model_contract/trace/origin；区域提交同时交换
  模型索引与值，拒绝 stale candidate，以及用默认值覆盖存活模型的外部候选。

### D5b 验证记录（2026-10-09）

- WSL GCC14 ARM64 全量构建通过，核对 **239 ELF**。构建同时进行首次成功的新增 Pi
  原生门禁；随后使用同一冻结源码运行相关原生 **52/52**，不是在 WSL 执行 ARM 测试。
- 新测试覆盖跨文件展开 → Prepared → Link → Scene；URI 去重/owner 链接；IR 生命周期；
  参数必填/默认/类型/枚举/逐层范围与未使用模型/主题义务；不绘制的模型更新；
  初值先于 TextArea 构造；协作构造；关键组件组合；区域安装/替换/收窄回滚、默认值覆盖
  和过时代次候选拒绝；重复组件交互/动作隔离；tooltip/choice/slider/scroll 最终树；
  原生生成 label 的 8192 节点/深度/保留字节预算与取消。
- **70 文件、120,571,474 字节**在整轮前后全量核对一致；单项前只核对声明依赖。
  相关 D1–D5、Scene/区域/输入快照/控件/任务/主题/加载回归通过。
- 用户此前“不管告警位，继续”的授权仅用于此私有 RAM runner；显式记录
  power_acknowledged=true，全局门禁未改。暂存仍读到 0x50005，逐项 current_flags=[0]，
  保留健康读数；这些结果不证明供电已稳定或绝无文件损伤风险。
- 初次编译的异步构造编辑误插入与测试私有检查编译选项已修正；三次早期原生失败均为
  新夹具的 Scene 节点索引、空参数组件声明和 child block/modifier 顺序错误，失败证据保留。
  没有把失败归因于硬件，也没有以编译成功代替原生通过。
- 风格检查通过：573 个生产文件/225 个测试文件，生产文件最大 687 行；git diff --check
  通过。本轮不代表完整 CTest、Wayland/V3D、视觉或动画 FPS 验收；正式桌面、原项目、
  旧构建缓存和 Windows 备份未替换或删除。

报告：`/home/ss/build/prism/validation/dsl-preparation-b601b442c524bbda-20261009T130929Z/REPORT.md`。
冻结指纹：`b601b442c524bbda12a7af51853349306aef10058e58d45da32aae4d5d90d510`。
验证后仅补记 Markdown；非 Markdown 输入逐项一致，后续部署须重新构建绑定文档指纹。

**下一步 D6**：落实模块 resource authority、来源所属模块与相对 URI、只读资源来源/包内
访问边界、资源身份/摘要及依赖归属，把声明所属来源交给 owner 链接，禁止把所有相对资源
默认解释成主入口目录。之后 D7 统一正式 Host/包工具入口、迁移应用与示例，D8 再做实体屏收束。

## 18. D6a：二进制来源、资源路由与 DSL 文件导入

整体 D1–D5b 已提交为 `8f7d8d2`，本段在此基础上实现并通过以下有界验收。

- SourceProvider 的 Read 保留 1 MiB/UTF-8/无 NUL 文本规则；ReadBinary 显式接受
  byte_limit，允许不透明字节，硬上限 256 MiB。目录与内存来源共用同一规范化路径、
  内容摘要和不可变 SourceLease。目录读取继续验证根归属、无 symlink、普通文件、
  大小和读前/读后身份；内存来源在复制条目前先检查本次限额。
- 每个 Provider 对象有独立 runtime instance；禁止复制对象重用 instance。它只用于
  运行时资源身份，不进入持久 lock，不充当版本号或 renderer ResourceId。
- ResourceContext 只持有冻结模块索引与显式 application 定义，没有模块 AST、Scene、
  Wayland 或 Skia。ApplicationModule 新增 resources，与模块清单 mount 使用同一结构。
  mount source 相对于所属模块根；相对资源路径始终相对于当前源文档目录。
- authority 仅从明确 mount 表解析；可访问本模块或直接声明的依赖。拒绝未知 authority、
  app/index authority 冲突、越界/编码路径及未声明依赖；短 `res://authority` 暂不推断入口，
  待 D6c 明确目录条目后实现。
- ResourceRef 保存 module/provider/instance/path/SHA256/size/kind/media；此段仅产生
  Binary + application/octet-stream，不假称已验证图片格式或支持字体/音频播放。
  ResourceLease 保留不可变字节，Provider/Context 销毁后字节仍有效；它不是 GPU lease。
  Read 前后核对相关 manifest；Verify 核对来源实例与当前内容，资源变化不能覆盖旧快照。
- `import "res://authority/path.prism" as Alias` 进入已有模块解析/导出规则，跨模块读取
  记录实际依赖，source hash/路径与 mount 参与内容锁和 implementation digest。
  相同来源/内容的新实例不改变持久 lock；运行时引用仍隔离实例。

```cpp
const auto graph = ResolveModules(index, application, entries, context);
const auto &unit = *graph->Source(graph->Entries()[0].symbol.source);
const auto cover = graph->Resources()->Read(unit.module, unit.source->path,
                                           "res://org.example.notes/cover.bin", 4 * 1024 * 1024);
// 完成候选准备后、发布前核对资源；解码/上传仍由相应消费者与 owner 负责。
graph->Resources()->Verify(cover);
```

本段没有切换生产 Host。`import resource`、Image 参数/常量的来源保留、Prepared/owner
typed 链接和数据资源锁留 D6b；`.prismres`/内嵌来源/工具留 D6c。D5b 的图片仍是 URI
引用，不应把本段的 standalone ResourceRef 当成图片链路已完成。

### D6a 验证记录（2026-10-09）

- WSL GCC14 ARM64 全量构建完成，记录 **240 ELF**；新增 Pi 原生测试与全量构建并行。
  随后以同一冻结源码执行相关原生 **53/53**，没有在 WSL 运行 ARM 测试。
- 新测试验证内存/目录的 NUL/非 UTF-8 二进制、文本限制、显式二进制限额、symlink
  拒绝、路径/authority/直接依赖检查；相同 URI/provider 名/内容的不同实例隔离、不可变
  字节独立保活、内容改写/增大/缩小/删除、读取后取消、读取中 mount manifest 变化。
  `res://` 跨模块导入实际经过 Bind → Expand → Prepared → Link；内容锁 round-trip、
  source 内容变化、依赖/mount 篡改，以及 runtime instance 不污染持久摘要均验证通过。
- 整轮前后 **71 文件、123,067,258 字节**全量校验一致；单项只校验声明依赖。
  相关 D1–D5、Scene、任务/加载与主题 CPU 回归通过。这不是完整 CTest、GPU/Wayland、
  视觉或动画 FPS 验收，也没有替换正式桌面、Pi 原项目/缓存或 Windows 备份。
- 沿用用户“不管告警位，继续”的私有 RAM 授权，显式记录 power_acknowledged=true。
  本轮暂存和逐项读数为 0x50000，逐项 current_flags=[0]；保留健康记录和全局默认门禁。
  这不证明历史供电问题已解决。首次新测试使用早期语法夹具，未限定的 String 无法通过
  语义绑定；已换为针对来源导入的有效组件夹具，原失败轮与日志保留。
- 代码规范通过：575 个生产文件、226 个测试文件，最大生产文件 687 行；
  git diff --check 通过。验证后只补记 Markdown，1122 个非 Markdown 输入逐项未变。

报告：`/home/ss/build/prism/validation/dsl-resource-f04fc7e02f06030f-20261009T133447Z/REPORT.md`。
冻结指纹：`f04fc7e02f06030f8e445361fdc176c1c072d72875d26dab6a0c9af6633a9f08`。
后续部署须重新构建，绑定补记后的完整源码/文档指纹。

**下一步 D6b**：将 data import 绑定为类型化资源值，携带字节来源/摘要，按属性 descriptor
检查期望种类与媒体；保留参数/常量实际声明来源，在 Prepared/组合中按资源身份去重，
由资源 owner 链接，并把实际读取的数据条目纳入内容锁。随后 D6c 复用同一接口接
`.prismres` 与内嵌 Provider/工具，完成后才进入 D7 正式 Host/应用入口迁移。

## 19. D6b：类型化数据导入、Prepared 与图片 owner（已实现）

按设计文档 D6b 契约接通显式 data import、注册资源属性、资源常量/参数、内容锁、
Prepared 来源保留、组合身份去重及异步内存 PNG 解码。所有生产与测试 resolver
同步迁移为接收完整 PreparedImage，保留单文件入口的文件源；不增加版本号。
D6c 和 D7 仍未完成；以下记录当前实现与真实 WSL/Pi 验证。

### 实现与示例

- 显式资源 import 形成不可变二进制快照，资源别名独立于模块命名空间。注册的
  ValueContract/ResourceContract 控制种类、媒体与大小；不判断 Image 等控件名。
- 资源常量、组件参数、默认值保留来源和 import span。Prepared/组合/SDK preload
  与 staged install 按完整资源身份去重，owner 直接异步解码快照字节，不重开 URI。
- 文件来源与资源快照使用同一 PreparedImage resolver 接口；生产单文件入口迁移
  留 D7。当前图片适配器为 PNG，媒体头通过仍需异步完整解码。
- 只导入数据不加载目标模块的无关 UI exports；后续模块 import 可以继续加载 exports。
  内容锁同步记录实际数据条目与 import 种类，不增加 schema/SDK/产品版本。
- 编码输入计入 Prepared retained budget 和 worker 预留。资源内存计数在不可变 Prepared
  创建时完成，后续 RetainedBytes 不重新分配集合或执行资源去重。
- 异步安装失败保留原界面，错误包含资源 import 的 URI/span；资源仍按既有 generation、
  注册、释放和 decoded lease 生命周期管理。
- 示例见模块设计的 D6b 小节。资源 document model 与资源 state 更新本步显式拒绝，
  不把编译期 ResourceLease 当作 Host 动态模型协议。

### D6b 验证记录（2026-10-10）

WSL GCC14 ARM64 **全量构建完成，242 个 ARM64 ELF**；专项 Pi 原生测试与全量
交叉构建并行，最终使用同一份完整构建执行相关原生 **57/57**。新增测试覆盖资源
常量/默认值/跨文件参数、最小数据闭包、内容锁、种类/媒体/字节预算、Prepared 独立
生命周期、组合身份隔离、真实 libpng 内存解码，以及 SDK preload/staged install、
失败来源、保留原场景和资源释放。没有打开 Wayland、render worker 或 GPU。

整轮前后全量校验的 **75 文件、141,778,674 字节**一致；单项只校验声明的依赖。
逐项健康读数 0x50000、current_flags=[0]，记录此前用户供电例外授权；全局门禁未改。
早期暂存曾读到 0x50005，原始记录保留，不据最终读数推断供电问题已解决。

首轮遗漏两个测试 resolver 签名、组合夹具组件名不匹配，已修正并保留原失败记录。
最终一轮首次暂存因 RAM 容量不足而未执行；仅清理本轮已结束且完整归档到 WSL 的
旧私有验证副本，随后新轮通过。正式桌面、Pi 原项目/缓存、会话及 Windows 备份未修改。

风格检查通过：579 个生产 C/C++ 文件、229 个测试/fixture/probe；生产最大 687 行。
冻结源码指纹：
79c11b0cbcd0146b716809b4f57b43ad9523ba17c3072ff03e7dcf8d194c9fa7。
验证后只补记 Markdown，1129 个非 Markdown 输入逐项保持一致；后续部署须重建绑定
完整源码指纹，不能直接沿用补记前的 manifest。

报告：
/home/ss/build/prism/validation/dsl-resource-binding-79c11b0cbcd0146b-20261009T161323Z/REPORT.md。

**下一步 D6c**：固定当前资源包索引/校验契约，实现只读文件包和同格式内嵌 Provider、
离线打包工具及畸形包/越界/损坏回归，复用既有来源身份与路由；随后 D7 统一正式
Host/工具/应用入口。以上 CPU/SDK 测试不代表视觉、真实 GPU、零拷贝或动画 FPS 验收。

## 20. D6c：只读资源包、内嵌来源与离线工具（已实现）

当前容器、限额、来源 metadata/内容锁、短 authority 与工具规范见
[DSL_RESOURCE_PACK.md](DSL_RESOURCE_PACK.md)。D6a/b 已提交为 `bd4dbf6`。
文件包/内嵌包共用 Reader 与 typed DTO，接入现有 SourceProvider 接口；
生产 Host 入口切换仍留 D7。

### 当前实现

- 固定 56 字节头部、有界 JSON 索引与未压缩 payload；不新增格式版本号。
  文件包保留只读 FD，内嵌包复制为不可变存储；两者复用相同校验与读取路径。
- 索引检查路径、排序、连续布局、大小、种类/媒体和目录入口；打开时校验索引摘要，
  逐项读取时校验内容摘要。VerifyAll 显式检查全部 payload，不把打开包当成完整校验。
- SourceBlob、ResourceRef 与当前内容锁同步保留容器摘要和类型声明；不同来源实例仍
  隔离缓存，持久锁不依赖运行时实例。已有目录来源明确记录空 metadata。
- 短 res://authority 只使用包索引明确声明的目录入口，继续检查直接依赖和 mount；
  不扫描目录或猜测默认文件名。
- 新增 prism-resource-pack build/verify；输入使用显式 typed spec 和已打开的目录根，
  规范排序、确定性生成、发布前完整验证；拒绝覆盖目标并清理失败临时文件。
- 编译层只处理不可变字节和来源身份；图片继续交给 D6b 的资源 owner 解码。当前不是
  零拷贝。Provider 创建与离线 Builder 的额外内存需在 D7 加载预算中明确预留。

### D6c 验证记录（2026-10-10）

WSL GCC14 ARM64 全量构建完成，记录 **244 个 ARM64 ELF**；新增测试在 Pi 运行时
与 WSL 全量构建并行。随后使用同一份完整构建，相关 Pi 原生 **58/58** 通过。
覆盖文件/内嵌模块导入、短 authority、图片 Prepared、内容锁及来源释放、畸形索引、
整数/布局/路径/媒体/预算/取消、内容损坏、文件变化、工具生成/验证与拒绝覆盖。
D1–D6b、Scene、SDK 资源、加载/任务和主题相关 CPU 回归同时通过。

整轮前后全量校验 **77 文件、144,735,242 字节**一致；单项只校验声明依赖。
逐项健康读数 0x50000/current_flags=0，保留用户供电例外授权和健康记录，全局默认
门禁未改。仅清理此前已结束、已归档的 D6b 私有 RAM 验证副本以释放空间，证据保留。
正式桌面、Pi 原项目/缓存、会话及 Windows 备份未修改。

风格检查通过：589 个生产文件、230 个测试/fixture/probe，最大生产文件 687 行。
首次专项编译的 Kind 名称冲突已改为 DecodeKind，原始失败日志保留。
冻结源码指纹：a890c9fdf0abbb0500dbbedb96ecf83e31abf820749a3aef25cec392e40df1e1。
验证后只补记 Markdown，1140 个非 Markdown 输入逐项保持一致；后续部署必须重新
构建绑定完整源码指纹。以上不是 Wayland/GPU、视觉、零拷贝或动画 FPS 验收。

报告：
/home/ss/build/prism/validation/dsl-resource-pack-a890c9fdf0abbb05-20261010T000921Z/REPORT.md。

**下一步 D7**：先统一生产加载请求、来源目录、编译器内容身份与候选准备接口，再把
Preview/Master/LoadPlan、主题/动效、全部应用和作者工具接到当前管线，删除旧 AOT
入口和作者版本参数，同步 Skill/starter。Preview 只等待自己的闭包，Master 保持
critical/deferred/Slot 和安装预算，候选失败保留原界面。完成后 D8 做原生与实体屏收束。

## 21. D7a：统一前端请求、实现身份与编译候选（已实现）

D6c 已提交为 `ba0830f`。本批规范见
[DSL_FRONTEND_COMPILATION.md](DSL_FRONTEND_COMPILATION.md)：一次请求只读取所选入口闭包，
共同执行解析/绑定，按 typed 结果准备 View/Loading/Theme/Motion；候选保留来源 receipt，
发布前可复核，释放 AST/IR。编译器身份从源码与构建设置生成，不接受生产占位摘要。
生产 Host/包元数据和任务预算在 D7b 迁移，全部作者入口、应用与工具在 D7c 同步收束。

### 实现与验收（2026-10-10）

- 新增 prism_frontend_compilation 库和 FrontendRequest/FrontendCandidate；调用方提供
  冻结 index、应用上下文、单个入口、结果种类、能力和可选 expected lock。
- 四类结果复用同一 Resolve/Bind；View 继续 Expand/Prepared，其他域取得注册 handler
  的 typed 定义。没有按控件名识别或失败后切旧 parser 的回退。
- FrontendImplementationDigest 来自实际源码/构建设置，有序输入清单由 CMake 生成。
  WSL 逐项核对清单，Pi 返回的实际编译器摘要与清单 SHA256 一致；不使用占位身份。
- 候选只保留结果、当前锁和去重的 source/manifest/data receipt，释放 AST/IR/index 和
  Provider。按原实例复核 Catalog、内容与声明；重复读取同一路径产生不同快照也拒绝。
  SourceBytes 仅统计源快照，不能当作完整任务或 Provider 内存预算。
- 测试覆盖坏 Master 不阻塞 Preview、并发只读编译、原 Provider 释放后结果保活、
  内容锁复用与来源实例隔离、四类结果/种类不匹配、各阶段限额和取消、源/图片变化与
  删除、资源包图片来源；加载定义不会提前读取 layout/critical/deferred 文件。

WSL GCC14 ARM64 全量交叉构建完成，**245 个 ARM64 ELF**。Pi 专项测试与 WSL 全量
构建并行，最终同一完整构建的相关 Pi 原生 **59/59** 通过；整轮前后全量校验
**78 文件、147,161,370 字节**一致，单项只校验声明依赖。
逐项健康读数 0x50000/current_flags=0，保留用户供电例外授权和全局默认门禁。
只清理已结束并已归档的 D6c 私有 RAM 副本，正式桌面与原项目/缓存、会话、备份未修改。

首次编译修正测试中的 Blueprint 字段与 compiler 命名空间；首次 Pi 轮发现复用旧夹具
存在未限定的 Number，已迁移为本测试所需的有效 typed 夹具。原始失败日志保留。
代码规范通过：593 个生产文件、231 个测试/fixture/probe，最大生产文件 687 行；
git diff --check 通过。冻结指纹：
bfb94c98c3a959fea5e801260da661de318bfc748f41a349bf21ddf419d76eae。
补记后 1146 个非 Markdown 输入逐项一致；后续部署须重建绑定完整源码指纹。

报告：
/home/ss/build/prism/validation/dsl-frontend-bfb94c98c3a959fe-20261010T011533Z/REPORT.md。
本轮是 CPU 编译/资源链验收，不是生产 Host 切换、Wayland/GPU、视觉或动画 FPS 验收。

**下一步 D7b**：定义并同步迁移包 frontend 元数据与来源目录，将统一候选接到 Host 的
Preview/Master 与 critical/deferred/Slot 调度，纳入 Provider 创建、编译峰值和结果保留
的任务预算；保留 Preview 独立闭包、工作线程来源复核与 owner 安装事务的边界。

## 22. D7b1：预算内来源创建与候选发布任务

规范见 [DSL_FRONTEND_TASKS.md](DSL_FRONTEND_TASKS.md)。先补齐 Host 迁移所需的任务边界：
typed 来源注册、共享预算准入后创建目录/文件包、编译候选、保持原 index 排队、单独工作线程
发布复核；发布结果释放来源上下文，并通过 View() 保活安装输入的结果预算。
来源/内容锁/domain/候选分别统计逻辑 owned storage；编译工作空间单独预约，不把
SourceBytes 当作峰值或完整 retained。当前工作空间预约不是 allocator/RSS 硬上限。

本批未切换生产 Host。包 frontend DTO、可信根解析、Slot typed lowering、LoadPlan 组合
与 critical/deferred 调度由 D7b 后续批次同步迁移，不增加旧 parser 失败回退。

### 实现与验收（2026-10-10）

- 目录/只读文件包使用 typed 注册描述；工厂在取得会话预算后创建 Provider/index，
  请求不持有前端、Scene 或业务对象；小请求与注册数量在排队前有界。
- 准备输出保留候选和原 index 及其预算。owner 选中后另交工作线程发布复核；
  发布结果不持有 Provider/index，View() 保活结果 lease，未发布结果不能直接取 View。
- Provider/索引/清单、内容锁、Loading/Theme/Motion 与候选持有值分别统计 owned storage。
  文件包未读 payload 不算内存；内嵌包统计 owned bytes。编译/复核工作空间显式预约，
  仍需后续实测校准，不是 allocator/RSS 硬上限。
- 覆盖预算准入前不打开来源、等待与发布阶段取消、来源与结果/诊断超预算、目录与包混合
  模块/图片、坏 Master 不阻塞独立 Preview、排队后源修改/删除/包变化、Loading 不提前
  读取布局/组件、发布失败保留已有 Prepared，以及输出/安装输入释放时归还预算。

WSL GCC14 ARM64 全量构建完成，**246 个 ELF**。最终专项 Pi 测试与 WSL 全量构建并行；
随后同一完整构建的相关原生 **62/62** 通过。整轮前后 **81 文件、150,768,082 字节**
校验一致，单项只校验声明依赖。最终逐项 0x50000/current_flags=0；早期专项暂存曾为
0x50005，按用户供电例外授权继续并记录，全局默认门禁未修改。

仅清理已结束且在 WSL 完整归档的 D7a 私有 RAM 副本；正式桌面、Pi 原项目/缓存、
会话和 Windows 备份未改动。风格检查：599 个生产文件、232 个测试/fixture/probe，
最大生产文件 687 行；git diff --check 通过。
冻结指纹 fdcb63f90afa9140d238a00e2245a79ce6090ddffd8cdd79fd79687c987cd9f3。
Pi 的生成实现摘要与源码/构建设置清单一致。补记后 1153 个非 Markdown 输入逐项不变；
后续部署仍须重建绑定完整源码指纹。本轮不代表 Host 切换、Wayland/GPU、视觉或 FPS 验收。

报告：
/home/ss/build/prism/validation/dsl-frontend-task-fdcb63f90afa9140-20261010T031759Z/REPORT.md。

**下一步 D7b2**：同步定义包 frontend DTO 与可信来源根解析，加入 Slot 的注册式 typed
lowering，把 LoadPlan/critical/deferred 及 Host Preview/Master 接入本批准备/发布任务；
应用清单与资源一起迁移，保留 Preview 首帧、owner 安装事务和实际呈现后的 deferred 边界。

## 23. D7b2a：注册式布局与发布结果组合

先补齐生产 Host 切换的 Slot/组合前置条件，再于 D7b2b 同步迁移包与调度入口。
本批规范与多文件示例见 [DSL_FRONTEND_COMPOSITION](DSL_FRONTEND_COMPOSITION.md)。

- Slot 通过 TypeLowering::Slot 和 slot_component PropertyKey 注册；身份字段不占用
  native 渲染槽。支持类型/字段改名、import 别名、常量及模板参数代入，不改写 AST。
- 新 FrontendKind::Layout 生成 PreparedLayout；节点路径在模板/Content 投影及几何
  声明剥离后确定。普通 View 拒绝 Slot；嵌套/Visual/交互占位被拒绝，呈现动画保留。
- MakeFrontendCompositionTask 接收已发布 Loading/Layout/critical View，生成现有
  LoadPlan 和不可变 View。挂载 ID 与导出名分开，路径/#Export、应用/来源注册位置、
  catalog/实现/能力及共享来源/资源包快照必须一致；不比较不同入口正常不同的源码
  模块闭包摘要。全部 critical 唯一到齐；deferred 不读取、不安装。
- 保留注册属性、model/主题约束、组件 origin/trace、图片引用及布局绘制顺序；验证
  Loading 初值。闭包文本按保守总和保持 8 MiB，图片不计入文本。
- 组合预留结果与 64 MiB 临时工作空间；所有输入持有原租约，最终 View 持有组合输出。
  失败、取消和预算不足不改变先前结果。ProviderContexts 随发布结果保留、计量。

### 验证

WSL GCC14 ARM64 全量构建 247 个 ELF。最终专项 4/4 与 WSL 全量构建并行，随后
同一冻结源码相关原生 **63/63** 通过。82 文件、154,660,722 字节整轮前后校验一致，
单项只核对声明依赖。clang-format 19、goto/800 行和 git diff --check 通过；604 自有
生产文件、233 测试文件，最大生产文件 687 行。

初轮暴露的非原生属性展开限制及错误比较不同入口闭包摘要已修复；测试夹具修正后
重新构建/运行，原始失败与被中断的首轮全量构建日志保留。最终 63 项均为
0x50000/current=0；早期专项中的 0x50005 使用既有用户授权并记录在私有 RAM runner。
仅清理已结束、WSL 完整归档且无进程引用的 D7b1/D5b RAM 测试副本，未操作正式桌面。

冻结指纹：387350d18bcfc4dbd06751c668c7ae7476bd44c9d4424b636a67e426ffc626f6。
生成实现摘要：f6054847aae9e45c9f98fdacfcd9c8d4ae83ab530d51cd5c63cdcbbe0600ac89。

报告：
/home/ss/build/prism/validation/dsl-frontend-composition-387350d18bcfc4db-20261010T042302Z/REPORT.md。

**下一步 D7b2b**：包 frontend typed DTO/可信根、全部相关清单/资源和 Host
Preview/Master/critical/deferred 入口同步迁移，复用本批任务；保留 Preview 首帧、
owner 安装事务和 Master 实际呈现后的 deferred 时序。为单元设置明确额度，验证
共享会话预算内确有双任务并行准入；默认两份约 104 MiB 准备请求加 64 MiB 余量
超过当前 256 MiB 会话额度，不能把两个 worker 等同于已实现并行。完整预算估算
与实际峰值测量需区分。本批不代表 Host 已切换、Wayland/V3D、视觉或动画 FPS 通过。


## 24. D7b2b：包前端与 Host 迁移

契约见 [DSL_PACKAGE_FRONTEND.md](DSL_PACKAGE_FRONTEND.md)。生产包现在使用 typed
frontend.master / frontend.preview，不再读取顶层 ui/preview 字符串，也不在编译失败
时退回旧 parser。launch 层只处理 typed 元数据，不依赖 DSL 或客户端渲染库。

- 可信包根在准备任务获准预算后 canonical/越界校验，再创建来源 Provider；Preview
  注册闭包独立，不读取 Master-only 来源或未调度的组件。
- Host 的两阶段入口复用统一准备、发布与组合任务；Preview 首次像素提交排队 Master
  CPU 准备，实际 Preview 呈现后才替换界面并创建业务，业务回调仍在 owner。
- critical 按 DAG 准备/发布、按布局顺序组合；Master 真正呈现后才调度 deferred。
  deferred 的工作线程验证入口、公共来源快照和模型约束，失败保留已安装 critical。
- SmallFrontendTaskLimits 明确预约约 84 MiB（4 MiB 来源、16 MiB 结果、64 MiB 工作
  空间及小请求）。默认会话预算内，两项真实准备 work 同时取得准入；不据此声称
  实际峰值或启动加速比。
- 七个生产应用包及 Counter starter 同步迁移到 import/export document、#导出入口、
  typed 模型和资源 import。View 显式默认值，Loading.Binding 提供加载图初值；动态图标
  使用 Core.Icon 枚举身份。Skill 与应用开发参考同步，不增加作者版本或旧格式映射。
- 修复原生回归暴露的安装/反馈独立场景漏传模型初值；共享反馈的接纳和计时遵守任务
  收起的输入屏障，恢复端点前不会声称按钮可交互。确定性测试覆盖屏障与动作不重放。

### 实现与验收（2026-10-10）

WSL GCC14 ARM64 全量构建 **248 个 ELF**，Pi 运行冻结副本时并行复建，均成功。
最终相关门禁 **74/74**：71 个 CPU/SDK 检查与 3 个隔离 Wayland/V3D 门禁。
三个门禁分别覆盖 18 个异步 Host 场景、14 个真实 owner/provider 场景、4 个真实
Notepad 场景；包括实际文件 IO、关闭确认、错误恢复、原生鼠标/键盘和编辑焦点保持。

整轮前后 **239 文件、253,614,998 字节**摘要一致，单项仅校验所需依赖。
电源采样均为 0x50000/current_flags=0；沿用用户对私有 RAM 部署的例外授权，默认
门禁未修改。私有 WM 均退出回收，正式服务、桌面、Pi 原项目/缓存/会话与 Windows
备份未改动。为释放 tmpfs，只清理完成且已在 WSL 归档的私有快照；两个失败轮额外
整包回读、核验文件与结果并归档后清理，失败证据保留。

源码冻结指纹：72bd187f0a02b96aa5c626343fc51a1c468d56ede47724ddea642f52053ec2c5。
风格检查：610 个生产文件、235 个测试/fixture/probe，最大生产文件 687 行；
git diff --check 通过。结果补记仅修改 Markdown，1168 个非 Markdown 输入逐项不变；
后续部署仍须重建绑定完整源码指纹。本轮不代表实体屏视觉、动画 FPS 或性能测量通过。

报告：/home/ss/build/prism/validation/dsl-host-frontend-72bd187f0a02b96a-20261010T071145Z/REPORT.md。

**下一步 D7c**：按 [作者入口收束规范](DSL_AUTHOR_FRONTEND.md) 分批推进，先做 D7c1
主题/动效编译入口与资源迁移，再做共享面板和作者工具；收束到统一模块编译/发布，
移除相应旧 AOT/parser 调用链，补齐 Skill 示例与工具验证。之后 D8 在实体屏收束
视觉、环境变化、取消/关闭与启动成本，再回到材质/GPU 保留和 Glass 动画主线。

## 25. D7c1：主题与动效作者入口

先提交 D7a–D7b2b 为 `a76e5e2`，再实施本批。当前 `PrepareTheme/PrepareMotion`、
`CompileTheme/CompileMotion` 和磁盘 `LoadTheme/LoadMotion` 均使用统一模块候选；
删除这些生产入口中的 ParseSyntax/LiteralDomainValues 直通链。

- 四个主题、三个动效包同步迁移为显式 import、export document Default。
- DirectorySourceProvider 锚定单包目录，所有导入留在包内；保留 ID、64 KiB 闭包和
  规范化值校验。主题与所选动效在最终快照生成前分别复核来源。
- 构建/安装保留包内模块文件路径。字符串便利入口只提供单个内存文件；其他来源
  使用 ModuleIndex，不隐式扫描磁盘、不保留旧裸作者格式回退。
- 新增多文件、常量/枚举、未引用文件、私有导出、路径/符号链接、大小及入口种类
  检查；自定义注册声明/字段别名通过真实作者入口，纯 domain 测试夹具留在 tests。
- 统一编译依赖仍为 CPU 纯值层。WM 符号审计未见客户端 Scene、ClientApplication、
  WaylandWindow 或 Skia renderer；不引入 Qt。同步主题调用点调度尚未改变。

### 验收（2026-10-10）

WSL GCC14 ARM64 构建 **249 个 ELF**；Pi 运行冻结副本期间并行复建成功。
专项 **8/8**，相关完整门禁 **75/75**（72 个 CPU/SDK 与 3 个隔离 Wayland/V3D
门禁）。整轮前后 **240 文件、269,937,948 字节**校验一致，电源均为
0x50000/current_flags=0。新作者测试另补做仅含自身与七个主题/动效来源的依赖校验，
通过后已修正后续 runner 的声明依赖表。

RAM 暂存容量不足的首次全量部署被门禁拒绝；先将上一轮已完成的 74/74 私有副本
完整回读归档、核验来源及结果且确认无进程引用后清理，再完成本轮。未操作正式
桌面、Pi 原项目/缓存/会话及 Windows 备份。测试和 probe 未进入生产包。

源码冻结指纹：15a629c91d9666e9c5c386a8949a51f6f4fb4f6fa7896ef7d2689d2dec0d0961。
完整报告：/home/ss/build/prism/validation/dsl-host-frontend-15a629c91d9666e9-20261010T081643Z/REPORT.md。
本轮不代表实体屏视觉、动画 FPS、性能测量或异步主题切换通过。

后续 D7c2 已完成，见下一节；D7c3 收束作者工具与 Skill，删除旧 AOT/parser
剩余调用和安装项，再进入 D8。

## 26. D7c2：Host 共享系统面板

当前反馈、确认和文件面板统一使用显式 import、export document Default、typed
models 和包内常量模块。契约与门禁见[共享系统面板](DSL_SHARED_PANELS.md)。

- `SharedPanelFrontendRequest` 只描述可信系统来源；准备、来源复核和发布复用
  `MasterLoadSession`，共享 Host 的调度器和会话预算。
- Preview 首次提交后排队反馈与 Master；Master 候选完成且 Preview 实际呈现后
  加载业务 DSO，按能力排队确认/文件面板。全部必需面板就绪后才安装 Master。
- 等待期间继续处理 Wayland/control；失败/关闭停止面板会话。保留真实呈现、输入
  快照、deferred 加载与业务 Ready 的时序，未增加版本或历史格式回退。
- 删除生产 `LoadUiSource` 裸资源加载与工作目录回退；构建/安装保留共享目录模块
  路径。测试夹具通过同一模块前端读取部署资源，probe 不进入生产包。

### 验收（2026-10-10）

WSL 构建 **250 个 ELF**；Pi 运行冻结副本期间并行复建通过且产物摘要一致。
专项 **12/12**，相关完整门禁 **80/80**（77 个 CPU/SDK 与 3 个隔离 Wayland/V3D
门禁，原生场景数分别为 19/14/4）。整轮前后 **247 文件、295,292,372 字节**
校验一致；电源均为 0x50000/current_flags=0。原生 WM 均已回收，证据回读到 WSL。
失败专项及其修正记录保留在报告中；未修改正式桌面和 Pi 原项目/缓存/会话。

源码冻结指纹：efb0a783a0d87be4c6b19bc3474e7952322020f4320db2ecc3be4c108846582d。
完整报告：/home/ss/build/prism/validation/dsl-host-frontend-efb0a783a0d87be4-20261010T093819Z/REPORT.md。

后续 D7c3 已完成，见下一节；之后 D8 实体屏及启动/关闭/环境变化验收，再回到材质
与动画主线。

## 27. D7c3：作者工具、Skill 与旧 AOT 清理

契约和命令见[作者工具](DSL_AUTHOR_TOOLS.md)。新增 CPU 离线 `prism-frontend`，
应用检查复用 PackageFrontendRequest、预算任务、来源复核发布、critical 组合及
deferred 模型/来源验证。主题/动效检查复用当前 LoadTheme/LoadMotion。

删除旧 AOT 库、编译器、包工具及安装项，同时删除其独有 parser、二进制 AST、
package manager、scene/modifier 共 28 个死文件。保留当前 Lexer、DocumentParser
和纯值前端接口。装饰/IPC/Tooltip 测试迁移至有效运行行为与当前严格包契约。
Skill/starter 增加当前命令、typed 资源导入和模块常量复用；布局及动效保持原设计。

### 验收（2026-10-10）

WSL 构建 **250 个 ELF**，并行复建摘要一致；专项 **10/10**，相关完整 **82/82**
（79 个 CPU/SDK、3 个隔离 Wayland/V3D，原生场景 19/14/4）。独立 starter ARM64
构建与资源核对通过；新安装暂存 81 个生产文件，无旧工具和 tests/probes/starter。
整轮前后 **251 文件、298,570,112 字节**校验一致，电源 0x50000/current_flags=0。
规范、Skill 与链接检查通过，原生 WM 已回收，证据回读并验证后清理私有 RAM 副本。

源码冻结指纹：542f2dc5f5bf25953f2462319ad2f02de54ceb16c7b249964f325d22651aaabf。
完整报告：/home/ss/build/prism/validation/dsl-host-frontend-542f2dc5f5bf2595-20261010T103849Z/REPORT.md。
本批未提交 commit、未替换正式桌面，不代表实体屏视觉、动画 FPS 或启动成本通过。

**下一步 D8**：在实体屏核对当前模块契约下的 Preview/Master、主题/动效和真实应用；
收束启动/关闭/环境变化及加载成本记录，再回到材质保留层和 Glass 动画主线。

## 28. D8a：实体屏、环境恢复与启动基线（2026-10-10）

D7c1–D7c3 已提交为 `e683516`。WSL GCC14 ARM64 重建成功，绑定干净提交与完整指纹
`24fb398ce70f29729afa1a8f3a69ccd6dcf9cc896e404763ec7da7351c9fd21e`，记录 250 个 ELF。
实现范围、指标定义及剩余条件见 [D8 集成验收与成本记录](DSL_D8_VALIDATION.md)。

独立 Pi tmpfs 副本通过 logind seat0/tty8 输出到 HDMI-A-2、1920×1080@60Hz，
WM 与真实客户端首次呈现均使用 V3D 4.2.14.0。用户确认实体屏画面及 Music 播放、
Preferences 主题、Notepad 文件面板取消/继续输入正常。临时会话最长两小时，
未替换正式程序/服务、既有远程会话、Pi 原项目/缓存或 Windows 备份。

四材质×两配色 8 组安装与 WM/客户端 generation 同步通过，应用 instance/PID 不变；
不存在的主题拒绝并保留原状态。1080p→720p→1080p 的实际模式、BSP 与客户端尺寸恢复
通过，最终恢复 Glass Dark。前后 77 文件、25,618,664 字节校验一致。

另行完成 8 组直接 Host + 8 组生产 launcher 启动矩阵，各一轮，包含真实 Music
Preview/Master/deferred/Ready、主题响应、取消/退出和资源回收。前后 79 文件、
39,064,989 字节校验一致；单项只校验对应依赖。供电均为 0x50000/current_flags=0。
实体屏及启动证据已回读 WSL；此前 82/82 证据未重复计为本轮执行。

**下一步 D8b**：补足 DSL 编译、真实缓存行为和候选/安装保留字节的分项成本，映射
并补齐 scale、加载期环境变化、关闭及材质降级的具体条件，再回到材质/GPU 保留层。
本轮仅为受共享负载影响的一轮启动基线，不是动画 FPS、输入延迟、Tint 投影视觉或
Glass 动画验收。文档补记在验证结束后进行，后续部署须重新绑定构建指纹。

## 29. D8b1：owner 计时与上传等待（2026-10-12）

按用户确认，先落地已查明的计时归属与无进展轮询问题。UI 自身 poll、Host 墙钟、
线程 CPU 与 render owner 的 Wayland 等待分开统计；上传等待不启动空工作预算，
已消费的 render 完成事件交回 Host 观察。控制唤醒、过期回执、取消与旧界面保留已覆盖。
新增测试/probe 保持在 tests，不增加运行日志或版本号。

WSL 全量 GCC14 ARM64 构建 251 ELF，Pi 私有副本 12/12 相关门禁通过，含真实
Host 19 场景、Notepad 4 场景。另采三轮 24 组/36 应用，单组原生结果通过；汇总
重复嵌入数据超过 8 MiB 而失败，失败记录保留并补做末尾全量校验，WSL 已从原始
文件重建。测试汇总改为引用原始文件，离线重放等价，后续构建 ELF 全部相同。
整轮 183 文件/136,389,623 字节前后一致；新口径、数据限制、指纹及 Pi 后续重启
情况见 [D8 记录](DSL_D8_VALIDATION.md)。不是本轮新实体屏或 FPS 验收。

后续固定为 **检测耗时 → 来源分析 → 用户确认 → 落地 → 相关验证**。
新数据仍有上千次非零超时 poll；源码确认 Preview 已完成 channel 留在等待集合，
又接收 scheduler 容量通知的路径。当时建议先收尾 Preview 编译会话，随后用户确认，
已在 D8b2 实施；不把残余循环都归因于图片上传或 Parser。

## 30. D8b2：Preview 通道收尾与下一项成本（2026-10-12）

Preview 编译终态结果取出后，停止并释放一次性 loader，使它退出容量通知和等待集合。
有效发布结果独立保活至 staged install，失败/取消/过期身份仍按原规则处理。
Master/deferred/待准入 channel 保留容量通知，不增加固定 sleep 或改变并发/预算默认值。

WSL GCC14 ARM64 全量 **253 ELF**；Pi **14/14 功能门禁**通过，包括生命周期 6 场景、
真实 Wayland/V3D Host 19 场景与 Notepad 4 场景。另行完成三轮 **24 组/36 应用**启动
矩阵与串行 CPU 成本 45 单元/9 对 Catalog；本轮 target 汇总实际写入成功。
186 文件/155,175,686 字节前后全量校验一致，单项仅检查依赖，供电均 0x0。
失败夹具及修正记录保留；未修改正式桌面/原项目/缓存/备份，不是新视觉或动画 FPS 验收。

单应用启动前缀 poll 中位从前轮 1161–2177 到本轮 86–93；两轮不是随机 A/B。
下一项确认来源：SDK Catalog 摘要/空索引 CPU 中位均约 **18.64ms**，每轮 15 个前端
单元重复建立索引。相同入口重复准备、EGL/首次 Render 是后续候选，来源复核仍保留。

**当时提出 D8b3，用户随后确认**：在冻结 Catalog 实例上关联线程安全的惰性摘要复用，保留 canonical
字节、注册变更敏感性、异常与层间依赖；先验证并发/变更/扩展/内容锁，再同配置复测。
本批 D8b2 未实施摘要缓存或模板缓存；D8b3 见下一节。
指标定义、分项数值与确定方案见 [D8 记录](DSL_D8_VALIDATION.md)。

冻结指纹：fbcc077b6c302d09da115b01dc575bb25f93f70949136b3f9e080a09604fbeeb。
报告：/home/ss/build/prism/validation/owner-cost-fbcc077b6c302d09-20261012T023325Z/REPORT.md。
文档在验证后补记，后续新部署须重建绑定完整指纹。

## 31. D8b3：Catalog 摘要复用完成，组件缓存暂缓（2026-10-12）

按用户确认，在每个 `FrozenCatalog` 内保存固定摘要及 once 状态，module 层首次计算
成功才发布；同实例并发读取复用、异常可重试，新冻结实例彼此隔离。保留 canonical
JSON/SHA、注册敏感性和层间依赖，不改变来源复核、内容锁、调度/预算或版本。
契约见 [类型注册](DSL_TYPE_REGISTRY_DESIGN.md)，详细记录见 [D8 第 9 节](DSL_D8_VALIDATION.md)。

WSL GCC14 ARM64 全量 **254 ELF**，Pi **32/32 相关功能门禁**（30 CPU/SDK、
真实 Wayland/V3D Host 19 场景、Notepad 4 场景）通过。另行完成三轮 **24 组/36 应用**
及 CPU **45 单元/9 对 Catalog**；runner 合计 34/34。旧冻结副本同配置基线与 WSL
新构建并行，旧 186 文件/155,175,686 字节、新 204 文件/190,931,262 字节前后一致。
单项只检查依赖，供电均 0x0，证据已回读。规范检查通过，测试/probe 不进入生产包。

重复摘要 CPU 中位 **18.598ms → 0.945µs**，首次摘要仍有 **25.253ms** 的单次成本。
15 单元任务 CPU 合计 **444.40–447.38ms → 88.05–90.39ms**；双 worker 未准备的单应用
请求→Master 中位 **545.62ms → 361.87ms**。相邻顺序采样，不是随机 A/B 或动画 FPS。

**组件缓存当前暂缓**：剩余重复 critical 编译 CPU 中位上界 18.42ms、deferred 4.04ms；
角色锁、Provider 实例、保留预算和共享取消均不能直接复用旧完整输出。
下一轮先拆 EGL 初始化约 97ms 与首次 Render 约 92ms 的 CPU/驱动/等待来源，
再形成可实施方案供用户确认；不直接改变 GPU 策略。

冻结指纹：0b11d2874989d20016bee9c8023f3ebf85825c8e76ae6a94b612cd63d1ccba22。
报告：/home/ss/build/prism/validation/owner-cost-0b11d2874989d200-20261012T025648Z/REPORT.md。
正式桌面/原项目/缓存/备份未修改。文档补记后保存非 Markdown 输入不变证明，
后续新部署仍须重建绑定完整当前指纹。

## 32. D8b4：EGL/Preview 首帧来源已拆，待用户确定下一项（2026-10-12）

只做诊断与设计，未修改生产优化逻辑。WSL 复用 D8b3 冻结对象/静态库，重新链接
仓库外测试包装，Pi 私有 Wayland/V3D 执行主轮 7 组/8 应用、缓存与 trace 4 组/4 应用。
这两轮供电均 0x0；整轮 33 文件前后校验一致，单项只校验依赖，归档已回读。
错误 socket 的 0 应用失败轮保留，不能计作通过。不是全量项目重建或动画 FPS 验收。

单应用三次中位：首次 GetDisplay **53.970ms 墙钟/53.721ms CPU**，Initialize
**35.313/24.160ms**；trace 确认 GetDisplay 内加载 Mesa/Gallium/LLVM 等依赖，
不能据文件名把全部 CPU 归为某个库。后续 MakeCurrent 约 7µs，当前不优先。

第一次 Render 是 **Preview**：**93.453ms 墙钟/89.559ms CPU**，其中 flushAndSubmit
**84.381/80.562ms**，内含 36 次 CompileShader 和 18 次 LinkProgram，合计约 37.468ms
CPU。嵌套项不相加，异步 submit 不代表 GPU 完成；剩余 CPU 不统称 SkSL。
仅换新的私有 native cache 后首帧 **242.716/239.084ms**，证实已有 Mesa cache 的影响。

另做 client-extension 查询入口 4 组/4 应用：三个启动前查询成功，不创建 Context/WSI，
后续 GetDisplay 约 0.118–0.202ms；查询自身约 132–134ms。**该轮有当前 0x50005 告警**，
按用户既有允许继续的授权执行，只用作入口证据，不与无告警轮次计算净收益。

候选顺序供用户选择：A 每个空闲独立 Host 显式准备驱动库；B 在 Preview **SDK Scene
安装事务完成后**提前派发 Master 纯 CPU 准备，保留真实 presented 安装门禁；
C 核实 capability 后使用有限 Skia PersistentCache；D 再拆安装链/重复图片派生成本。
A/B 前移或重叠工作，不消除 CPU；C 的 source/binary 命中收益不同。组件缓存继续暂缓。
**下一步必须先由用户确定方案，再实施和针对验证**，详见 [D8 第 10 节](DSL_D8_VALIDATION.md)。

报告：/home/ss/build/prism/validation/gpu-cost-7147813ea95874df-20261012T032014Z/REPORT.md。
生产输入沿用 D8b3 冻结身份，诊断有独立链接身份；正式服务/项目/缓存/备份未修改。

## 33. D8b5：实施 A/B，C 暂缓（2026-10-12）

用户确认 A 每个 idle Host 显式准备驱动库、B Preview Scene 安装完成后提前派发
Master 纯 CPU 准备。新增 PrepareDriver 为可选幂等阶段，纳入 WorkerReady 准备时间，
不创建 Context/窗口，失败保留冷初始化。B 保留 Preview presented 安装门禁，并把
新的提前失败暂存到该门禁后；无 Preview 的失败保持立即报告。来源、预算、线程归属、
控制优先和 deferred 门禁不改变，不增加版本号或实施 C。

WSL 增量构建完成全部目标，记录 256 ELF；旧 D8b3 冻结基线与构建并行。Pi **17/17**
专项条目通过：13 个 CPU/SDK、真实 Host 19 场景、Notepad 4 场景及两个成本探针。
每份新旧载荷各采直接启动 7 组/8 应用与生产池 6 组/6 应用，prime 单列；整轮前后
全量/单项依赖验证通过，采样时不哈希，全部私有进程回收并回读证据。

Master 提前派发和呈现门禁已由真实顺序验证。待命 PSS 约 4.61 → 19.31 MiB；
驱动查询成本移到请求前，不代表消除。生产池混合中位变慢，但较慢样本有当前电源
告警，只有一对无当前告警样本；不能宣称稳定提速或据此判回退。补池与首帧确有并行，
本批不改变策略，C 保留待讨论。实际结果、限制与证据见 [D8 第 11 节](DSL_D8_VALIDATION.md)。

## 34. D8b6：完整流程测量与下一方案确认（2026-10-12）

沿用 D8b5 冻结生产输入，仅增加仓库外诊断与文档，没有实现下一生产优化。Pi 私有
Wayland/V3D 实测 direct 24 组/36 应用、生产 launcher 24 组/36 应用，以及 GPU/安装
配对分项 14 组/16 应用，共 **62 组/88 应用**；另外三个 prime 单列。两个计时轮串行，
WSL 测试包装交叉构建与 Pi 主矩阵并行；整轮前后 37/38 文件一致，单项仅校验依赖。
全部私有进程回收，原始事件与证据回读 WSL；当前告警变化样本单独分层。

无当前告警端点的 direct 2 workers 单应用，请求→Preview 冷/预准备约 **231/162ms**，
请求→Master 约 **336/270ms**。完整新进程→Master 都约 393–394ms，说明准备前移，
没有消除总工作。生产 pool0/pool1 请求→Preview 约 **282/223ms**，Ready 约 **330/264ms**；
Ready 不是 MasterPresented。双应用并发和补池仍有竞争，不据小样本增大池或 worker。

已确定优先来源：首 Preview Render 约 **93ms 墙钟/90ms CPU**，program 构造约
58ms CPU。GLSL/binary cache 可触及的 program 内工作上界分别约 **16.6/53.2–53.5ms
CPU**，不等于净收益。10 个实际 GL Context 均确认 binary 能力，尚无 PersistentCache。
Master 安装约 **53ms 墙钟/12.6ms owner CPU**；首上传等待由 render owner 前一帧覆盖，
最后 ACK→Link 仅约 0.10ms，不能再归因空轮询。重复图片、候选构造重叠和二次 Build
分别记录，未改代码。详见 [D8 第 12 节](DSL_D8_VALIDATION.md)。

**待用户确认：优先做 C 的有限外部缓存实验**，比较无缓存/GLSL/backend binary 的冷
miss、同进程新 Context 与跨进程 hit、拒绝/损坏恢复及净 CPU/墙钟/PSS/字节成本；
然后再决定生产接入。安装链候选构造与 ACK 等待重叠（约 8.5ms 现有墙钟上界）和
不可变解码结果复用留作后续。组件缓存、GPU 提交策略、池容量不扩展。

生产身份仍为 `6b9c3d5f654d2a510d50dd069ad2f1f5591790b7394a52e62c82c1dcb5160120`，
基于 e683516 的未提交工作区；1,163 个非 Markdown 输入复核一致，不冒用补记文档
后的全源码指纹。主报告：
`/home/ss/build/prism/validation/flow-cost-8da769585237f5a5-20261012T042919Z/REPORT.md`。
不是新的全项目构建/全历史回归、实体屏或动画 FPS 验收，正式服务/项目/缓存/会话/
备份未改。后续新部署须重新绑定完整当前源码。

## 35. D8b7：C 缓存对照完成，生产接入暂缓（2026-10-12）

按用户确认，在仓库外完成有限 Skia PersistentCache 包装，WSL GCC14 ARM64 重链接
冻结生产对象/库。Pi 私有 Wayland/V3D **28 组/31 应用**与单列 prime 全部通过：
三轮 none/GLSL/binary miss→跨进程 hit，三个 original 控制，同进程两次全新不共享
Context，以及三类坏条目/驱动 binary 拒绝恢复。没有修改生产或正式桌面。

全部供电端点读取成功、current_flags=0；35 文件/28,436,920 字节整轮前后相同，
单项仅核对依赖，计时不哈希。原始 JSON/events/log/Prism blob 已回读校验 472 文件，
重复 Mesa 副本不归档，seed inventory 保留；首次导出界限失败保留，无须重跑目标。

首 Preview Render CPU 中位 none **87.61ms**、GLSL hit **75.74ms**、binary hit
**73.89ms**。binary 的 program 工作降得更多，但装载本身约 **18.51ms CPU**，
program 外编译成本也变高；此前 53ms 不是净收益。三轮配对 Master 改善中位 GLSL
约 **10.71ms**、binary **9.28ms**，binary 有一次墙钟回退，不能称启动稳定优于 GLSL。
GLSL/binary miss 首 Render CPU 分别增加约 **7.14/9.13ms**。

GLSL/binary 均 24 项，文件约 **50,328/190,300 字节**，hit load CPU **2.99/4.06ms**。
三个 binary hit 生命周期均 24/24 驱动接受，无正常回退；辅助 Copy/Mipmap shader
绕过缓存是源码候选，尚未用栈确认，不据初始化后移假设改驱动或取消帧。

**用户确认暂缓 C1，保留实验数据与候选契约**：完整启动收益约 2%/3%，且 miss 有
额外成本，目前不优先承担生产缓存维护。GLSL provider/Skia adapter 的分层、内存
预算、异步准备/写回、namespace 与关闭回退仅作为后续候选，未实施。
安装构造重叠同步降低优先级。下一轮测实际交互和连续动画逐帧成本，遵循
“测量与归因 → 方案 → 用户确认 → 实现与复测”。

生产身份仍为 D8b5 `6b9c3d5f654d2a510d50dd069ad2f1f5591790b7394a52e62c82c1dcb5160120`，
非 Markdown 输入复核 1,163 文件不变。细节见 [D8 第 13 节](DSL_D8_VALIDATION.md)。
报告：`/home/ss/build/prism/validation/shader-cache-c4d0f96d3da23701-20261012T050748Z/REPORT.md`。
不代表实体屏、动画 FPS、全历史回归或补记文档后的新生产构建；正式项目/服务/缓存/
会话和备份未改。

## 36. D8b8：交互与动画成本已测，先解决实体屏提交链（2026-10-12）

按用户要求先提交 `f9b30fb`，再用干净提交完成 WSL GCC14 ARM64 全量构建，256 ELF；
本轮源码指纹 `0249e9ac967b90116bb33bcc2cd2f9bf9819ffe502d5bbdb1b61cc4880206537`。
新增探针/包装/分析器均在仓库外，没有接入 shader cache 或修改生产调度。

Pi 三轮 headless 通用/真实 Notepad 24+12 用例，一轮实体 DRM 通用/Notepad 8+4
用例，共 48/48 原生门槛通过；先行 smoke 单列。四轮均做 28 文件前后全量校验，
单项仅查依赖，计时不哈希/IPC 轮询；全部端点 current_flags=0，保留历史 0x50000。
真实 tty8 会话及 scope 回收，VT/seat/getty/原 sessions 恢复，正式桌面及备份未改。

主要结论：

- 60Hz 实体屏 continuous KMS 间隔 P50/P95 **33.333/33.335ms**，control/wrapped
  都是 121 swap/4 秒。headless 合成事件约 16ms，不能替代实体呈现。
- DRM WM commit CPU P95 **9.953ms**，client GLES **3.018ms**；数值动画仅
  **0.017ms**。各范围嵌套或分属不同线程，不能相加计算帧延迟。
- Notepad Square Light 展开/收起 WM commit CPU P95 **14.407/14.012ms**，
  客户端 GLES wall P95 **25.993/20.813ms**，动画提交全窗口修复；需要区分 owner
  投影必需变化与重复静态 replay。Glass Dark 仍是严格即时降级，不计入翻起动画。
- 提前 Build 的 headless CPU 可省上界约 0.14ms/提交，DRM 约 0.38ms；优先级
  低于实体提交链。NO_MODIFIERS=1 是测量条件，格式影响尚未隔离。

**待用户确认的顺序：**

1. 先针对实际 DRM，细分 scene build/render/import/submit/output commit，与
   frame callback、opportunity 和 KMS present 对齐，定位约 30 次/秒的节奏来源。
2. 按来源选单项修复并同条件对照，保留按需静置、不可变快照和精确终点/输入采用；
   不能绕过帧许可或无条件开启 60Hz 轮询来掩盖问题。
3. 再设计任务静态 owner/panel 的有界 retained layer 与 live backdrop 分层接口，
   解决真实全窗口动画成本，随后评估提前 Build。shader cache 继续暂缓。

详见 [D8 第 14 节](DSL_D8_VALIDATION.md)。统一报告：
`/home/ss/build/prism/validation/frame-cost-summary-20261012/REPORT.md`。
失败探针、网络中断、静态边界证明的事后离线补证和全部原始输入保留；动态 receipt/
answer 未覆盖仍记未观测。本轮只做测量与方案，不替代历史全套回归或 GPU 时长测量。

## 37. D8b9：实体 30FPS 已定位，scanout 策略待落地（2026-10-12）

沿用 `f9b30fb` 冻结生产输入，WSL 构建仓库外观察器，Pi 七个短轮 **14/14** 专项
control/wrapped 用例通过。没有改生产或正式桌面。拆解后确认 scene build 主成本在
绘制入口/交换链配置之前，output commit、nonblocking atomic 和实际绘制 API 都短；
NO_MODIFIERS=0 没有改善，不能据此先改格式策略。

实际 Pi wlroots 与 sysroot SHA 相同，但有官方 0.18.2 参考没有的 SPB 早期纹理获取
和 primary/overlay 直出尝试。改用精确 DSO 门控证明做单变量对照：仅 WM 设置
`WLR_SCENE_DISABLE_DIRECT_SCANOUT=1`，保留真实 V3D/GLES 合成、1080p60、原动画
和 NO_MODIFIERS=1；随后独立恢复默认，复用同一个 observer ELF。

**默认→关闭→恢复，control/wrapped 都复现约 30→60→30FPS**：swaps/4 秒分别
121/240/121，KMS P95 33.337/16.669/33.336ms，backend seq +2/+1/+2；
Scene Build CPU P95 **5.909/0.632/5.702ms**。本负载的吞吐损失已定位到该尝试链。
它门控普通直出与 overlay 一起，尚未细分到某个私有函数或 fence；不是关闭 GPU。
没有继续做会改变 culling 的 visibility 实验。

**下一步待用户确认：**把 scanout 策略集中为 WM/后端配置，Pi 先采用已验证的 GPU
合成基线，保留启用选项；以相同负载与真实应用、任务投影、popup/材质、静置、resize
及主题交互复测。不能把 GPU/vendor 特例耦合到应用/DSL。后续再讨论 eligibility、
失败候选缓存或 wlroots 修订；当前不修改动画时间线、shader cache 或无条件帧轮询。

前后全量/单项依赖及 DSO 核对一致，计时无哈希/IPC 轮询；端点均 current_flags=0，
全部私有会话回收并恢复 VT/seat/getty/sessions，正式服务/项目/缓存/备份未改。
混合 GPU timer 不是纯 GPU 时间，驱动绝对 present/receipt 有符号偏差保留；控制组和
seq/间隔反转提供独立吞吐依据。详见 [D8 第 15 节](DSL_D8_VALIDATION.md) 与
`/home/ss/build/prism/validation/drm-cost-summary-20261012/REPORT.md`。
补文档后仅复核冻结生产输入，不称新全量构建、历史全套通过或所有应用稳定 60FPS。

## 38. D8b10：集中策略完成，下一轮细分复杂任务帧节奏（2026-10-12）

用户确认继续后，实施 [WM 渲染启动策略](WM_RENDER_POLICY.md)：typed 配置与
`--scanout auto|compose`，默认 auto、Pi 显式 compose。策略只在 scene 初始化时应用，
session/runtime 只向 WM 转发；不耦合应用/DSL，不改帧许可、visibility 或 modifiers。
typed status 区分当前策略与允许尝试，不承诺实际直出。没有版本增加或兼容层。

WSL GCC14 ARM64 完整构建成功，257 ELF；本次未提交输入指纹
`9e5ff7f49553c0140f435bf5cb61ab63c5af32d6590518607b0032ab96d6c1b3`。
Pi **3/3 unit、8/8 实体 DRM/V3D 用例及两策略真实会话**通过。compose/auto 的
同负载 control/wrapped 四秒 swaps 为 **240/240 与 121/121**，KMS P95
**16.668 与 33.336ms**，WM scene commit CPU P95 **0.910 与 6.043ms**。
这是通用 continuous 有限负载的 60/30FPS 对照，不是全桌面 FPS 承诺。

真实会话覆盖四 Shell 角色映射/就绪、Music/Preferences/Notepad Master、私有 IPC、实际策略转发、
六次材质/配色、fullscreen committed resize、2.5 秒静置低频提交及正常退出回收。
NO_MODIFIERS=1 保持；计时不哈希/轮询，所有健康端点 current_flags=0。正式服务、
Pi 原项目/缓存和 Windows 备份未改，没有打包安装。

**下一轮先测量与分析，方案仍需用户确认：**复杂 Notepad Square opening 的 KMS
中位仍约 33.33ms，而 WM commit CPU P95 仅 0.794ms，客户端 GLES wall
P50/P95 5.477/20.386ms。应先对齐 opportunity、flush/swap、提交与 KMS 相位和
等待来源，不能仅用尾部超预算解释每两刷新一次。随后再确定静态保留层、重复 replay/
Build 或调度的具体改动；不先优化约 0.016ms 的数值动画，不直接承诺缓存解决 30FPS。
Glass task 仍即时降级，shader cache 暂缓。

见 [D8 第 16 节](DSL_D8_VALIDATION.md) 及
`/home/ss/build/prism/validation/scanout-policy-summary-20261012/REPORT.md`。
两次计时前工具失败、依赖清单及 IPC 约束修正、原始事件和回收证据均保留。
全部原生执行结束后仅补记 Markdown，并核对非 Markdown 输入不变；不称补记后的
新全量构建或全历史回归通过。

## 39. D8b11：复杂 Notepad 相位已分离，下一项先查 GPU 就绪与 DRM 同步（2026-10-12）

本轮只做测量和归因，生产优化尚未实施。WSL GCC14完整构建257 ELF，与D8b10字节相同；
两个Pi DRM/V3D短轮共**8/8**原生功能用例通过，compose/1080p60/NO_MODIFIERS=1。
Square真实翻起/收起，Glass按契约即时降级；不冒充玻璃动画、视觉批准或历史全套回归。

**已确认成本：**首次Issue→UI打开约14ms、关闭约43ms；稳态通常约0.1ms。
打开稳态机会内Build CPU约3–4ms；关闭稳态为零仍有flush/Swap尾部。v1稳态opening
21帧为12个delta2/九个delta1，不能称恒定30FPS；feedback仅用2/8槽，无容量瓶颈。

**已确认边界：**同帧actual feedback与WM output严格配对。v2补到真实receiver；有
GLES4.352ms、Swap0.276ms、WM已收buffer、commit0.594ms，actual仍delta2的反例。
因此仅Build复用不能保证全路径60FPS；许可已在上一输出仍在途时交付，不能先认定
存在固定一帧UI许可税。GPU/fence/DRM/latch剩余段尚未分开。

**下一项待用户确认：**沿用冻结Square负载，先核对目标DRM/V3D/fence可用事件与身份，
做有限被动同步链诊断，必要时才补异步GPU timestamp；分开producer就绪、WM依赖、
atomic排入及flip。根据结果再确认一个生产修复：静态owner/panel保留与投影、WM
合成/损伤/同步边界，或有证据的KMS提交相位。首次Host/UI交付单列；shader cache暂缓。
不以无界轮询、提前callback或更改swap interval替代来源分析。

两轮分开报告；各case八端点current_flags均0，但v1 capture、v2外层初始采到5，
不能称连续健康基线或推断欠压为某帧原因。三个内联观察缺口与buffer顺序候选限制保留。
前后全量/单项依赖/DSO一致，owned进程与VT/seat/getty/sessions恢复，正式环境未改。
详见[D8第17节](DSL_D8_VALIDATION.md)及
`/home/ss/build/prism/validation/notepad-phase-summary-20261012/REPORT.md`。

## 40. D8b12：已证实串行GPU成本，下一项通用retained图层对照待确认（2026-10-13）

本轮只测量和形成方案，生产渲染未改。WSL GCC14完整构建257 ELF与D8b11相同；
Pi DRM/V3D compose/1080p60/NO_MODIFIERS=1的完整kernel-on轮**2/2**功能通过。
28个严格Intermediate packet全部六个非重叠client render job，WM finished-fence64
依赖明确指向本packet末client job并后序执行。opening/closing串行和中位
**27.528/27.368ms**（client约21ms+WM约6ms），已超过16.67ms预算；不是纯GPU时间。
CPU快Swap/commit不等于GPU就绪，优先级收敛到重复GPU绘制、离屏组和全窗口修复。

原严格三case冷展开失败保留；另建仅诊断的continuation，冷segment false及原aggregate
失败不放宽，允许采后续周期。off1/2、on2/2通过，24warm segment原门禁通过；冷flush
曾CPU266.593ms，单列准备成本。仍有部分delta2在WM done较早时发生，atomic arm/latch
未知，不能把每个miss均归因GPU。六个RCL具体绘制语义未独立命名。

**下一项待用户确定：**通用GPU retained paint layer有限对照，稳定owner/panel内容一次
光栅化后复用纹理，仅更新投影/透明与最终合成。接口为通用绘制片段，WM/Skia不得识别
应用/任务控件名；不可变候选、渲染线程资源独占、独立content key、完整环境/live失效、
tight bounds、有限显存/条目、Context loss/材质回退必须同时设计。

验证job数/串行跨度、WM依赖和actual KMS，以及终态/输入/静置/失效/回收；若减少GPU
工作后仍miss，再单独隔离commit-tail/arm/latch。冷flush准备时机另列，shader cache暂缓。
不同时变更动画时钟、帧许可或材质来扩大实验范围。

五轮整轮前后/单项/DSO/capture校验一致，私有trace无丢失且全局状态/实例/VT/会话恢复。
电源端点混合0/5，不称连续健康或on/off零开销；正式环境未改，不是历史全套或视觉验收。
见[D8第18节](DSL_D8_VALIDATION.md)及
`/home/ss/build/prism/validation/notepad-sync-summary-20261013/REPORT.md`。


## 41. D8b13：透视层有效边界先于内容缓存，待确认后单项落地（2026-10-13）

本轮仍为诊断。WSL完整构建257 ELF与D8b12相同；Pi Square Light/DRM/V3D/compose/
1080p60的22严格Intermediate帧，四重项稳定为owner离屏7.734ms、owner输出合成
4.081ms、panel离屏3.223ms、panel输出合成5.839ms（各自P50，不相加分位数）。
两离屏目标2048×1536，完整STORE/BO/texture/FBO/proxy链精确；两默认输出1920×1080
保留strong candidate，WSI直接附件身份缺口与部分GL扩展调用未覆盖均明确。

**新增确定来源：**600×360可见panel在透视时取消tight opacity hint，逻辑层成为
1920×1080、底层2048×1536；阶段内稳定的116命令/223glyphs仍逐帧重绘。owner/panel
同帧顺序复用同FBO/BO，不能用backend ID当内容身份；opening owner实际七个内容
指纹，closing稳定，必须支持live失效。UI lifetime与DisplayList代际分别关联。

**下一步A待用户确认：**通用局部ink bounds与安全投影边界，保留阴影/clip/嵌套/未知
及穿越投影平面的回退，不直接删除保守条件、不硬编码card尺寸或应用/控件名。
单项复测目标大小、四job与client/WM实际完成及KMS、视觉边缘/终态/输入/环境失效。
随后再决定B通用GPU层复用：稳定panel优先，owner按内容更新，独立content身份、
render线程所有权、有界资源与材质回退。不能由面积比或这一单项预先承诺60FPS。

v1 wrapped功能通过/control冷失败；v2两整体冷失败保留，仅后续**12/12 warm gates**
单列通过。342主RCL+342generic CPU快照与private trace完整性/回收独立审计通过，
不称功能整轮/性能或视觉验收。两轮payload/DSO/源码输入不变，正式环境未改。
冷flush/KMS相位/Glass仍开放，shader cache暂缓。见[D8第19节](DSL_D8_VALIDATION.md)
与`/home/ss/build/prism/validation/notepad-target-summary-20261013/REPORT.md`。


## 42. D8b14：A 已落地，剩余 owner/WM 成本继续按证据决定（2026-10-13）

通用 opacity 入口局部 ink、组内相对变换、嵌套合并及安全投影 hint 已接入 CPU/GLES
共享回放。设备 AA、仿射 blur、未知边界与投影平面回退明确；不逆映透视 AABB、不以
clip/repair或应用名缩边界。没有引入版本、生产调试开关或 GPU 缓存 B。

WSL 完整构建258 ELF；Pi针对性原生/GPU **5/5**。同ELF full对照中严格warm帧
21→30，panel物理目标2048×1536→1024×512（面积1/6），client作业6→5，输出合成
融合为一个root任务。逐帧client串行开/关P50约21.7/21.0→13.7/13.7ms；加依赖WM
约28.0/27.3→20.2/20.1ms。full有观察器扰动且不是pure GPU，不能直接称稳定60FPS。

minimal同ELF去除重观察器后功能 **2/2**、原warm **12/12**；交付节奏仍有约50ms
间隔，缺少实际逐帧presentation DTO。full旧冷失败保留，整体1/2、warm12/12，
不扩大为整轮全过。极端圆角AA初始单测失败经新/旧/无界三路复现，生产新旧exact；
放大边界用矩形隔离后严格像素阈值不变，最终5/5，测试变化与动画冻结输入单列绑定。

下一项先针对owner全窗口离屏（仍2048×1536、约7.8–7.9ms）及WM合成分析内容稳定
性、失效边界与剩余预算，再由用户确定B有限GPU内容复用；opening owner有live内容，
不可整体冻结。冷flush、Glass及KMS呈现残差继续保留，shader cache暂缓。

两轮payload/单项依赖/DSO/trace回收与VT/seat/session恢复分别记录；供电端点混合，
非连续健康基线。未安装/替换正式服务。详见[D8第20节](DSL_D8_VALIDATION.md)与
`/home/ss/build/prism/validation/opacity-bounds-summary-20261013/REPORT.md`。
