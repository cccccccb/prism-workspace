# DSL 类型注册、属性绑定与统一编译设计

日期：2026-10-09。状态：**D1–D3 与 D4a/b 属性绑定、Scene 契约及 TypedModuleIR 已实现；D4c1 扩展注册已完成，D4c2 几何注册已完成，D4c3a/b/c Loading、Theme、Motion 域已完成；D5a/b 展开与准备/owner 契约已实现；D6a/b 来源、类型化资源与图片 owner 已实现；D6c 资源包/D7 入口待实现**。
模块/资源语法见[模块设计](DSL_MODULE_SYSTEM_DESIGN.md)；
分批实施见[执行计划](DSL_MODULE_IMPLEMENTATION_PLAN.md)，当前 C++ 注册接口与示例见其第 6 节。
本文件描述完整目标接口与职责，不能把全部拟议字段当已实现 API。
遵循[首次 Release 前规则](RELEASE_POLICY.md)：当前只注册一个开发契约，不新增版本号
或历史属性/模块兼容层。运行时快照和资源 generation 继续保留。

## 1. 一条编译管线

```text
SourceProvider → Document AST → ImportResolver / ModuleGraph
 → FrozenCatalog + 文件词法符号表 → BoundModule
 → 类型/属性/绑定/结构校验 → TypedModuleIR
 → 注册的 lowering / 模板展开 → PreparedModule / LoadPlan
 → UI 线程资源链接与事务安装 → Scene / FramePacket
 → Render worker / Skia → Wayland
```

AST 仅表示语法；BoundModule 仅表示解析后的符号关系；TypedModuleIR 具有属性契约与
表达式类型；PreparedModule 已展开可复用组件，并包含可链接的符号资源引用。
不能让一个 SyntaxNode 同时背负 IO、模块求解、控件构造、live Scene 与 GPU 对象。

CompileContext 显式携带 SourceSnapshot、CatalogLease、ModuleLock、目标能力、诊断与
预算。没有静态全局“当前模块/当前来源”；并行任务不能修改同一注册表或借用可变 AST。
相同源文件在不同模块/内容闭包下编译的结果可能不同，缓存必须保留这个上下文。

## 2. 名称与身份

| 身份 | 含义 | 生命周期 |
| --- | --- | --- |
| ModuleInstanceId | 确切模块 id、来源与实现摘要的目录实例 | 单个冻结目录/锁定图 |
| StableSymbolId | 模块发布者维护的稳定语义身份 | 跨构建可校验，不随注册顺序变化 |
| TypeId | 当前 Catalog 的密集类型索引 | 不可裸写入持久包或跨进程协议 |
| PropertyId | 当前 Catalog 的属性契约索引 | 连同所属类型使用 |
| PropertySlot | lowering 后节点中的 canonical 存储位置 | 绑定/状态/动画执行使用 |
| BehaviorId / LoweringId | 可信实现或模板策略身份 | 由 CatalogLease 保活 |
| SourceId | Provider、来源实例、规范 URI 与内容身份 | 读取/诊断/缓存 |

StableSymbolId 是显式分配的语义标识，不能把 std::hash(name) 当稳定 ID。TypeRef 与
PropertyRef 至少包含所属 ModuleInstanceId 与语义符号；本地密集索引只是加速。
同名不同摘要的实现不能覆盖；持久产物读取时先核对稳定身份和描述符摘要，再
重建本进程索引。函数指针只存在于受信本地 Catalog，不能通过 JSON 或网络传输。

内建 native 符号使用集中维护的常量；源码模块可由构建工具按声明的模块/导出路径
生成并写入符号索引，作者不必为每个局部控件手写 UUID。改名直接迁移引用，不为
未发布名称保留旧 alias。相对文件属于导入者的模块实例，文件命名空间与 SourceId
区分其导出，不为文件建立额外模块版本。

查名称是语言入口必需的符号表操作，允许散列表/排序表；禁止后续重回
`if (node.name == "Button")` 或按名称写一套属性提取流程。

## 3. CatalogBuilder 与冻结

创建阶段使用可变 Builder，发布阶段只读：

1. Host/SDK 在业务 UI 加载之前注册基础值类型、原语、控件模板、属性、enum、扩展及
   域声明；注册函数具名，按依赖顺序安装模块贡献。
2. 模块清单与源导出的声明经校验后加入待解析图；普通模块只能增加声明式内容，不能
   从外部 JSON 安装 native 函数或提升权限。
3. Freeze 校验重复身份/名称、未解析基类型/属性、继承环、声明依赖和能力约束，然后生成
   不可变 descriptor/索引。内容摘要由 module 层在首次请求时按现有 canonical JSON/SHA
   规则计算；不让 schema 反向依赖 module 或加密库。
4. 编译任务只持有 `shared_ptr<const FrozenCatalog>` 或等价 CatalogLease；Scene 与
   Prepared 保留对应代目录，直到最后消费者退出。
5. 后续可信目录更新创建一个新代；新 load 使用新代，旧 load 不就地修改。首版 native
   注册只来自已链接的 SDK 代码，不引入新的动态控件插件 ABI 或运行中卸载代码。

`FrozenCatalog` 不可按值复制，通过 `CatalogLease` 共享。同一冻结实例关联固定大小的
摘要与 `std::once_flag`：并发首次请求只发布一个完整成功结果，之后复用同一摘要；
计算异常保持原错误且允许后续重试，不留下有效缓存。描述符本身仍只读。新 Freeze
产生独立状态，旧实例摘要不会随 Builder 后续注册变化；不使用地址索引的全局缓存。
这只复用本进程内同一实例的摘要，不复用来源文件、编译候选或 GPU 资源，不代替内容锁
及发布前来源复核；launcher 的独立进程之间也不共享这个状态。

“SDK Catalog”是 SDK 提供的目录与应用显式声明、校验后的 UI 模块索引形成的封闭视图。
只从这些目录读取当前实现；相对文件只在声明来源根内读取。应用模块不能覆盖 `Prism.*`
受信命名空间。环境路径或 cwd 不构成隐式注册/优先级规则。

Host 待命池可以预热标准 Catalog 与只读索引。分配应用后只准备应用自己的依赖闭包；
注册过程不创建应用 Scene、业务模块、EGL 或窗口，不把预热误写为应用已呈现。

实现时区分 **SdkCatalogSnapshot**（当前实现与标准注册索引）和
**ResolvedCatalogSnapshot**（本次 lock 图选中的模块实例及源码导出签名）。前者支持
模块来源解析；后者在 import 图/签名闭包完整后 Freeze，供 binder 并行读取。不能为了
解析一个新文件，就往已经给 Scene 或编译任务使用的目录里追加类型。源码组件的
实现体可在签名就绪后继续并行准备，其签名与内容身份已在该事务内固定。

## 4. 描述符需要包含什么

下列是概念接口，不是已经新增的 C++ API。实际头文件按职责拆分，遵守 800 行限制。

### TypeDescriptor

| 字段 | 用途 |
| --- | --- |
| key / family | 类型所属模块、身份与语义家族，不添加 apiVersion |
| role | VisualNode、LoadRoot、LoadUnit、ThemeRoot、MotionRoot、Geometry、Attachment 等 |
| implementation | Primitive、DeclarativeTemplate 或 RegisteredLowering |
| parameters / positionalOrder | 具名字段、位置参数映射、必需项和默认值 |
| properties / traits | 可用属性及能力，不从 Kind 数值区间推断 |
| children | 允许的子角色、数量、默认 children 参数和父上下文要求 |
| constraints | 完整参数/树约束对应的具名策略 |
| lowering | 展开模板或输出 typed IR 的具名实现 |

TypeDescriptor 不是 live widget 工厂。准备线程只生成值；构造 Scene、注册资源和
安装输入身份仍属于 UI 所有者。真实布局/绘制/输入原语可保留 typed Kind/BehaviorId
分派；第三方声明式控件优先组合这些原语，不要求 Skia 认识每个控件名称。

### PropertyDescriptor

| 字段 | 用途 |
| --- | --- |
| owner / symbol / canonicalTarget | 所属类型、属性契约与最终写入目标 |
| valueType / unit / defaultValue | 类型、单位和当前属性的默认语义 |
| allowedSources | Literal、Parameter、ModelBinding、ThemeRef、ResourceRef 等 |
| constraints / codec | 结构化范围/枚举规则与专用值转换策略 |
| affects | Layout/Paint/Composite/Input 等明确失效影响；不隐含增加布局 |
| bindingPolicy | 可读写、单向/双向、连续预览/提交/取消以及事件来源 |
| animationPolicy | 支持的状态/transition、插值器、连续性和中断策略 |
| lower / access | 降低到 canonical 值/槽，以及运行期 typed 访问策略 |

Property 的读取和写入都经过同一 metadata。组件参数不是随意写入 live node 的
字符串字典；它们经类型检查再变成依赖表达式与 canonical 槽。
无 Input 失效能力的核心接口先明确映射现有行为，不仅增加一个未被消费的 dirty 位。

当前 `DslProperty` 的 64 位 allowed_properties 不能成为新语言的属性上限。
前端使用按 TypeId 分组的 PropertySet/位集或排序表，允许扩展属性数量。第一步 lowering
可以继续把基础属性映射到现有 DslProperty/Kind；这个内部快速表示不限制组件公开参数，
也不把外部 PropertyId 强转成旧 enum。需要新增原生运行期字段时，单独实现访问策略。

### Extension、enum 与域描述符

- ModifierDescriptor 注册接收者 traits、参数 schema、唯一性及具名 handler；
  `.state`、`.gesture`、`.transition` 和 `.clip()` 走同一扩展解析入口。
- AttachmentDescriptor 注册 Contour 等非普通子节点的合法父角色、字段与 lowering。
  不通过遍历 children 时比较 `"Contour"` 跳过视觉编译。
- EnumDescriptor 把 easing、状态条件、align 等名字映射为 typed 枚举；范围或未知值
  在解析阶段报错，不在各编译器复制相同名称判断。
- Theme/Motion/Loading 的 `Number`、`Palette`、`Timing`、`PanelProjection`、`Binding`
  等是域内注册声明。parser 只识别调用语法；域验证 handler 消费已绑定的 typed 参数。
- ConstraintRegistry 保存跨字段/父子关系策略，例如 Progress 的 value 范围、Slider
  域和 Visual 子树禁止交互。允许策略中的数值/角色判断，禁止回查作者控件名决定逻辑。

## 5. 注册示意与具名策略

```cpp
// 概念伪代码；名称仅在注册处出现。非当前可编译 API。
void RegisterControls(CatalogBuilder &builder, const ControlsModule &module)
{
    auto button = builder.DefineType(module, symbols::Button);
    button.SetName("Button");
    button.SetRole(NodeRole::VisualNode);
    button.SetFamily(families::Button);
    button.AddProperty(properties::Padding, "padding", paddingDescriptor);
    button.AddProperty(properties::Action, "action", actionDescriptor);
    button.SetLowering(lowerings::ButtonTemplate);
}
```

属性描述符与具名 codec/validator 的实现由对应模块文件提供；参数解码器由 schema
统一生成/派发。手写 specialized lowerer 接收 `ButtonArgs` 等 typed 参数结构或按强
类型 ParameterId 访问的 ArgumentView，不再从 SyntaxNode 逐个 `Get("padding")`。

核心 dispatcher 的概念流程为：

```text
type = scope.ResolveType(call.qualifiedName)
args = Binder.BindArguments(type.parameters, call.arguments)
children = Binder.BindChildren(type.children, call.children)
Validator.Check(type, args, children, context)
ir = LoweringRegistry.Get(type.lowering).Lower(args, children, context)
```

注册名、参数名和 diagnostic 名称集中维护一次。策略对象可使用具名函数、成员或
只读 callable object；不保存长 lambda，不把整个 DSL 处理藏在初始化 callback 中。
元数据可由受信构建描述生成，但生成器也必须校验；它不是第二套未经验证的 schema。

新控件只组合已有原语时，应只增加模块/模板注册。新增原生绘制、布局或输入能力时
仍须实现相应 primitive/backend 行为；注册表不能凭名字自动生成这些语义。

## 6. 当前属性绑定

每个属性只提供当前契约。Binder 按目标类型读取 descriptor，校验输入类型/单位/范围，
再输出 canonical 槽；不存在版本视图匹配、旧单位适配或跨 API 转换表。

绑定更新必须再次校验值，不只检查初值。重复检测按 canonical 槽覆盖 literal、binding、
主题引用和 modifier。相同 state 条件同槽重复仍拒绝；不同条件优先级按当前状态契约。
transition 使用同一槽与注册插值能力，不在渲染线程解释另一种属性语义。

只读、双向或连续值能力按已实现策略检查。类型变更时直接修改描述符和调用方；当前
源与目标之间必要的普通值 codec 不等于发布版本兼容，不建立空 CompatibilityRegistry。

## 7. 表达式、绑定与运行期热路径

TypedExpr 首版限于 Literal、ParameterRef、ModelBindingRef、ThemeTokenRef、ResourceRef、
EnumRef 和 ComponentRef；不增加任意算术/函数/脚本引擎。
组件调用作为 Load.Unit 的参数值时是 ComponentInvocationExpr，表示待准备模板实例，
不是在解析时执行构造函数。所有模型 binding 在入口有类型声明并检查依赖环。

Binder 输出 BindingPlan：源 model 槽、目标实例路径/PropertySlot、值类型、转换策略、
失效规则及必要的输入事件契约。Scene 安装后缓存为已解析的节点/字段访问句柄；
Host 的现有字符串 binding ABI 可以在边界查一次并转 handle，不因此破坏业务 ABI。
运行时只处理 typed 值和 dirty，不逐次查 TypeName/PropertyName 或遍历 schema。

主题引用保存语义 token 身份，按安装/当前主题快照取值；可保留现有 `"@token"` 的
输入形式，但编译后不是待搜索的字符串。资源引用在 UI 线程链接实际版本化句柄，
遵守图片的有序上传/释放队列；一个名字解析成功不代表资源 ready。

动画继续由 UI 线程单调时间求值，FramePacket 不可变。Render worker 只回放命令、
资源及已计算呈现值；registry/schema/模块解析不进入逐帧渲染。增加可扩展性不以
每帧动态反射或每控件虚拟 callback 作为代价。

## 8. Domain 输出与当前协议

| 注册域 | 编译结果 | 能力校验 |
| --- | --- | --- |
| Visual / 控件模板 | PreparedNode、绑定/状态/资源引用 | primitive 支持与现有最终树限制 |
| Loading | LoadPlan 与稳定挂载位置 | critical/deferred/after/Slot 规则 |
| Theme | ThemeSnapshot 与延后 token | 当前 target codec/capability，继续校验 schema |
| Motion | MotionSet 与 typed 呈现配方 | motion 字段、投影与 target 编码能力 |
| Geometry / Attachment | Contour/Recipe 等不可变几何 | 父类型能力、几何/clip/input/effect 限制 |

作者不在 Theme/MotionSet/Interface 调用中填写语言/API 版本；当前域描述符决定语义。
OutputEncoder 只生成配套当前实现的结构，不遍历旧 wire schema 选择兼容输出，不因
内部新增字段递增 schema/ABI 编号。修改时同时更新生产方、消费方与验证。

已有字段和值、必要外部协议能力校验保留；缺失必需能力明确失败，不静默丢字段。
WM 只消费 typed 协议，不引入 ModuleGraph、TypeRegistry 或第三方 UI 工厂。
版本化资源命令中的 generation 是运行时归属，仍遵守现有匹配/队列规则。
首次 Release 后再根据已发布契约建立必要兼容规则。

## 9. 代码拆分与扩展边界

以下为拟议职责分组，目录命名在实施时与 CMake 一起确定：

| 组 | 责任 |
| --- | --- |
| syntax/document | lexer、SourceSpan、import/export/声明、通用调用和值 |
| module/source | SourceUri、Provider、资源索引/SourceLease、路径读取 |
| module/resolver | 当前来源解析、ModuleGraph、词法符号表、内容 lock DTO |
| schema/catalog | Descriptor、Builder/Freeze、稳定身份与本地索引 |
| semantic/binder | 当前类型/属性/参数绑定、诊断与约束派发 |
| semantic/lowering | 基础原语/控件模板/各域的具名策略，按模块拆文件 |
| prepared/bundle | 不可变 IR、格式/内容验证、缓存与内存计费 |
| runtime/adapters | 与既有 MasterLoadSession、LinkComponent、Scene 安装连接 |

不把全部功能塞入当前 778 行 `dsl_frontend.cpp`；每个 owned C/C++ 文件仍最多 800 行。
生产实现不链接测试 Provider/probe；测试注册的虚拟类型与 schema 在 tests 中。
旧 64 位表可以在迁移时暂作 internal lowering 适配，完成切换后不得留成另一套
语言 schema，避免两份属性规则逐步漂移。

设计验收的关键不是 registry 类名，而是：新增声明式控件或当前属性不用修改
通用 parser/中央名称 dispatcher；未知符号仍严格失败；最终运行值、输入和像素语义
有可重复验证的来源。


## 10. D4a 当前实现边界（2026-10-09）

当前接口为 `ValueContract`、`PropertyBinder`、Catalog 局部 `PropertyRef` 和
`NodePropertyContract`。Prepare/Link/Scene 持有同一冻结目录，Model/Theme 更新和
state/transition 使用 canonical native slot 及该目录约束。注册的原生能力不能超过
当前实际实现，模块声明 IR 已由 D4b 补齐，状态/过渡/手势 schema 已由 D4c1 补齐，几何/附件已由 D4c2 补齐，域仍待 D4c3。
完整接口说明、可信注册示例及 25/25 Pi 验证见
[实施计划第 9 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#9-d4-分批实现统一语义绑定2026-10-09)。
公开属性无 64 位上限；本批实际 Scene lowering 仍使用有限的 DslProperty 原生槽，
没有降低到原生槽的属性不会被伪装成可运行控件。D4a 不是模块实例或参数绑定已经执行。


## 11. D4b 类型化模块 IR（已完成）

当前实现以 `ValueTypeDescriptor`、`TypedModuleIR` 和 `BindModule` 连接 D3 作用域与
D4a 属性槽。Core 标量/枚举、组件签名、显式 document model 与常量保持注册身份，
调用节点不做 AST 名称替换。接口、代码示例、预算和 D5 强制代入校验见
[实施计划第 10 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#10-d4b声明值类型与不可变模块-ir)。
完整域/扩展绑定由 D4c 继续，实际 Host 包作者入口仍待 D7 统一。


## 12. D4c1 扩展注册（已完成）

扩展按 ExtensionDescriptor 与字段 role 绑定，当前 State/Transition/Gesture 策略共用
ExtensionBinder；元数据条件/easing 来自注册的 enum 语义映射。Prepare 和模块 IR
同步迁移，运行时协议保持同一个开发契约。详见
[实施计划第 11 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#11-d4c注册扩展与域分批执行)。
几何/附件已由 D4c2 补齐；域声明和最终 Host 作者入口尚待 D4c3/D7。


## 13. D4c2 几何注册（已完成）

GeometryDescriptor/field role 和共享 GeometryBinder 负责 Contour、路径命令及附件
recipe 的绑定；模块 IR 保留 canonical geometry 值与注册身份，Scene 保留附件的
注册数值范围并在 Theme 更新时校验。契约、作者示例和动态几何边界见
[实施计划第 12 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#12-d4c2注册几何与附件-recipe)。


## 14. D4c3a：Loading 域（已完成）

DomainDescriptor/DomainFieldRole 和同步 DomainValueResolver/DomainBinder 为 Loading
提供可注册的当前声明、字段和枚举语义。TypedDeclaration.domain/loading 拥有纯准备
结果；LoadingDomainHandler 按策略/角色降低，不比较作者名称。跨字段类型选择与
模块强 enum/const 校验共用 binder，目录参与 native export/lock/digest。
API、预算、示例与测试见[实施计划第 13 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#13-d4c3共享域绑定按消费职责迁移)。
Theme/Motion 尚待 D4c3b/c，资源句柄与生产入口统一仍待 D6/D7。


## 15. D4c3b：Theme 域（已完成）

Prism.Theme 注册八类域声明及配色/输入形状/装饰枚举。共享 DomainBinder 支持描述符
定位角色及拥有自身契约的 DomainTokenReference；ThemeDomainHandler 按策略/角色
生成 ThemeDefinition，base 与每个 palette 都校验引用图和完整外观。完整快照必须
关联实际匹配的 MotionSet，不通过伪造数据或降 wire schema 绕过完整验证。
单文件 Prepare/Compile/Load 与模块 IR 共用处理器，作者 schemaVersion 已删除，输出5
保持不变。相关原生39/39通过，范围与证据见实施计划第14节。Motion 仍待D4c3c；
正式 import/资源挂载仍待 D6/D7。


## 16. D4c3c：Motion 域（已完成）

Prism.Motion 注册 MotionSet、Timing、Transition、TaskPresentation、PanelHidden、OwnerOpen、
PanelProjection 与 Easing。共享 Binder 校验静态值/枚举/上下文，MotionDomainHandler 按
角色关联时序和呈现配方；MotionDefinition 拥有根/catalog/完整 MotionSet。作者 version
已删除，不新增输出编号；时序-only与完整几何是显式能力，而非历史 parser 分支。
WSL全量构建与Pi独立RAM相关原生44/44通过，范围与证据见实施计划第15节。
D4已完成；D5组件展开、D6来源与D7正式入口继续按依赖顺序实施。


## 17. D5a：纯组件展开（已实现）

TypeDescriptor 注册 TypeLowering::Content 和 Nodes value type，目录冻结校验并将能力纳入
内容摘要。TypedNodeList 保存调用方声明；ExpandComponent 从不可变 IR 按身份实例化，
每次 Content 投影创建独立实例/节点，转发参数保留词法环境与模型槽，不重建 AST。
ExpandedComponent 保活 IR/catalog/source，携带最终属性、扩展、几何、标量参数义务及
实例链。参数代入后重新校验值/来源/范围/祖先/效果；展开的节点/实例/步骤/深度/复制字节
独立计费。原生相关45/45通过，供电例外及证据见实施计划第16节。
D5b Prepared/owner 模型安装更新和原生生成节点预算已完成，D6/D7 接来源与正式入口。


## 18. D5b：AST-free 准备与 owner 模型契约（已实现）

PrepareExpandedComponent 按已绑定 TypeKey/PropertyRef 降低；模型槽和逐层参数/属性约束转成
运行时值契约，包含默认值、必填性、枚举成员以及未使用的模型/Theme 参数义务。Scene 更新
通过预建模型索引检验约束，不查 AST 或控件作者名。初值在节点/编辑器及最终控件树校验前赋值。
关键组件组合、主题候选、区域替换和协作构造保留契约及来源表；区域提交拒绝模型被默认值
覆盖或候选过期。原生 label 与单文件入口共用实现，生成节点计入最终预算。相关原生52/52
通过，证据和正式 Host 尚待 D7 的边界见实施计划第17节。

D6a 已统一二进制来源与相对路径/authority 路由，`res://` DSL 文件导入进入模块图和
内容锁，相关原生 53/53。ResourceRef 当前仅为不透明 Binary；typed data import、
Image 参数/常量来源和 Prepared/owner 链接由 D6b 实现，资源包/内嵌来源由 D6c 实现，
详见实施计划第18节。解析器继续不按控件名称执行资源逻辑。
