# 统一前端编译候选接口

日期：2026-10-10。D7a 已实现并通过相关原生验收，不增加版本号。生产应用/Host 已于 D7b2b 切换，主题/动效入口见
[D7c1 作者规范](DSL_AUTHOR_FRONTEND.md)；共享面板与作者工具由 D7c 后续批次完成。本接口不提供失败后调用旧 parser 的回退。

## 1. 入口与结果

可信调用方先注册目录、资源包或内嵌 SourceProvider 及模块清单，冻结 ModuleIndex。
FrontendRequest 明确保存 ApplicationModule、一个 ModuleEntryRequest、目标 FrontendKind、
能力清单和可选 expected_lock。每次请求只解析该入口闭包，不把 Preview 与 Master
合并成一个必需同时成功的编译请求。

```cpp
FrontendRequest request;
request.application = {{"org.example.notes"}, {"notes"}, "app",
                       {{"Prism.Controls"}, {"org.example.widgets"}}};
request.entry = {"Preview", "Preview.prism#Preview"};
request.kind = FrontendKind::View;
request.capabilities = {"Raster", "Text"};
auto candidate = PrepareFrontend(index, request, stop);
candidate.VerifySources(index, stop); // 在工作线程完成发布前复核。
const auto &prepared = std::get<PreparedComponent>(candidate.Payload());
// 资源 owner 和安装事务在下一阶段接收 prepared。
```

ResolveModules → expected lock 核对 → BindModule 是共同入口。View 继续经过
ExpandComponent → PrepareExpandedComponent；Loading、Theme、Motion 返回各自注册 handler
产生的 LoadDefinition、ThemeDefinition、MotionDefinition。匹配 typed 结果，不按根节点
名称字符串派发。目标种类不匹配明确报错，不能自动尝试其他 parser。

D7b2a 增加显式 Layout 请求，经 ExpandComponent → PrepareExpandedLayout 产生
PreparedLayout。只有此模式可包含注册式 Slot。布局和 critical View 的发布结果经
[前端组合任务](DSL_FRONTEND_COMPOSITION.md)组合；普通 View 仍拒绝 Slot。
SourceBytes 统计来源/清单/数据快照，DslSourceBytes 单独统计 DSL 文件闭包文本，
避免将图片算入加载计划的文本上限。

单根调用简写由同一个文档 parser 形成 Default 导出；其中的符号仍需显式 import 并使用
限定名，不自动注入旧入口的全局控件名。显式 document 使用 #Export。
View 的 document models、组件实例来源和资源字节保持 D5/D6 契约。Loading 定义中的
layout/component 路径仍是未读取的后续工作；Theme 的 MotionSet 链接也仍由调用方完成。

## 2. 构建身份

FrontendImplementationDigest 来自 CMake 生成的源码内容摘要，不使用固定占位字符串、
Git commit、时间戳或产品版本号。输入涵盖自有 runtime、theme、contracts、animation、
对应公开头、lexer 与构建配方，以及编译器标识/版本、目标、编译选项和定义。
这是保守的实现身份；相关目录里暂时不属于编译器闭包的代码变化也可以导致失效。

构建目录 prism/runtime/frontend-identity/inputs.sha256 保存有序的逐文件摘要及构建设置
摘要，生成头只嵌入最终 SHA256。源码变化触发 CMake 重配和身份重编；Markdown、测试
与资源内容不参与编译器身份，它们分别由文档记录和资源/内容锁负责。
该摘要不是整个工具链、sysroot 和外部库的完整可复现构建证明；WSL 构建 manifest
继续保存源码指纹、配置与 ELF 哈希。非标准插件代码仍须由 SDK 目录自身的实现身份覆盖。

## 3. 候选、复核与生命周期

FrontendCandidate 只持有 typed payload、ComponentSource、当前内容锁、锁摘要和本次实际
读取的不可变字节 receipt。编译结束释放 AST、ResolvedModuleGraph、TypedModuleIR、
ExpandedComponent，不把它们带到 Scene 或渲染线程；候选也不保活 ModuleIndex/Provider。
共享 CatalogLease、图片 SourceLease 与 domain 的已绑定值按各自原有契约保活。

receipt 按 provider instance 与规范路径去重，包含实际源文档、实际涉及模块的清单和
数据资源；同一路径的重复快照若内容或声明不同则拒绝。VerifySources 接收原冻结 index，检查 Catalog 内容身份、原 Provider 实例及逐项内容、
长度和声明；更换实例、修改/删除/增大源或资源都失败，保留具体 URI。取消保持取消错误。
同样字节的另一个 Provider 可重新编译并验证同一持久锁，但不能代替旧候选的原始来源。

PrepareFrontend 在返回候选前执行一次复核；如果任务完成后还排队等待安装，Host 必须
在工作线程重新复核后发布，不能在 owner/vsync 回调中同步读取整个闭包。复核不是文件
系统的原子锁；通过后仍使用候选已冻结的字节，不在图片 owner 中重新按 URI 打开。
候选失败与旧界面的保留由现有安装事务负责，编译接口不修改 live Scene。

SourceBytes 统计去重后的源文档/清单/数据快照字节，默认总上限 32 MiB，可收紧。
图、语义绑定、展开、Prepared 各阶段继续使用自己的限额。这个数**不是**完整 retained
memory 或峰值：Provider/内嵌包创建、锁/descriptor/domain/编译临时结构及结果的内存，
在 D7b 接入 TaskScheduler 时必须另外计入预算；不能拿 SourceBytes 作为任务预留。
D7b1 已实现[来源/候选持有统计与两阶段加载任务](DSL_FRONTEND_TASKS.md)，
Host 调度接入与编译工作空间的实测校准仍待后续完成。

## 4. D7 执行顺序

1. **D7a（已完成）**：本统一请求、构建身份、四类候选和来源复核接口；相关有界原生验证。
2. **D7b**：先接[有预算的来源与发布任务](DSL_FRONTEND_TASKS.md)（D7b1），再同步包的
   frontend 元数据和 Host Preview/Master、LoadPlan、critical/deferred/Slot 调度；
   为 Provider/编译/结果建立明确任务预算。
3. **D7c**：统一主题/动效、共享任务 UI、全部应用、作者工具；直接移除旧 AOT 入口和
   作者版本参数，同步 Skill、starter 与示例，不保留历史读取分支。
4. **D8**：有界原生与实体屏检查、输入/取消/失败保留、启动与并行加载成本；再回材质动画。

这些是实施批次，不是多个同时长期维护的格式或运行管线。

## 5. 当前验收

WSL 全量 GCC14 ARM64 构建完成，245 个 ELF；专项 Pi 与全量构建并行，随后相关原生
59/59 通过。View/Loading/Theme/Motion、Preview 闭包隔离、并发只读、来源释放、内容锁、
限额/取消和发布前来源变化已验证，Pi 的实现摘要与构建生成的清单一致。
完整记录见[实施计划](DSL_MODULE_IMPLEMENTATION_PLAN.md)第 21 节。
Host/作者入口迁移、完整任务内存预算和实体屏验证仍按 D7b/c、D8 继续。
