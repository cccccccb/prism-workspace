# 前端加载任务、来源目录与预算

日期：2026-10-10。不增加版本号。D7b1 建立本任务边界，D7b2a/b2b 已将包前端、
Host Preview/Master、critical/deferred/Slot 接入；当前包契约见
[DSL_PACKAGE_FRONTEND.md](DSL_PACKAGE_FRONTEND.md)。正式桌面部署与实体屏验收另行收束。

## 1. 准备与发布

候选可能排队等待 Preview 呈现、依赖完成或安装额度。来源复核不能在 owner/vsync 中同步
读取，也不能在原 Provider 已销毁后用新实例代替。使用两阶段任务：

1. MakeFrontendTask 只验证和移动有界 typed 请求，不打开文件或创建 Provider。
2. TaskScheduler 先获取完整会话预算，工作线程再创建来源、模块索引并执行统一编译。
3. 准备输出保存候选和原冻结 index，全部计入该输出的 retained lease；此时不能取 View 安装。
4. owner 选中即将安装的候选，提交 MakeFrontendPublicationTask。原输出在排队和复核期间
   继续持有原预算；工作线程用原 index/Provider 复核全部 receipt。
5. 发布输出只保存冻结候选，不保存 index/Provider；失败仅返回诊断，不提供可安装 View。
   释放准备输出后，原来源目录、资源包 FD、索引和清单记录随其预算一起释放。
6. published->View() 返回的 PreparedComponent 保活发布输出及其 lease，直到 owner 安装链释放。

复核通过后只使用冻结字节，不按 URI 再开图片。复核不是文件系统原子锁；发布到安装之间
再次修改文件，不会改变已发布界面。失败/取消不修改 live Scene；原界面的保留仍由既有
owner 安装事务负责。

```cpp
FrontendTaskRequest request;
request.id = prepare_id;
request.sources.providers.push_back(FrontendDirectorySource{{"notes"}, trusted_root});
request.frontend.application = {{"org.example.notes"}, {"notes"}, "", {{"Prism.Controls"}}};
request.frontend.entry = {"Preview", "Preview.prism#Preview"};
channel->Submit(MakeFrontendTask(std::move(request)));

// 下一次 owner turn：检查 TaskCompletion.error，再读取 typed 输出/诊断。
auto prepared = std::dynamic_pointer_cast<const FrontendTaskOutput>(completion.output);
channel->Submit(MakeFrontendPublicationTask(publish_id, prepared));

// 另一次 owner turn：只接受 IsPublished() 且没有 Diagnostic() 的输出。
auto published = std::dynamic_pointer_cast<const FrontendTaskOutput>(completion.output);
auto view = published->View(); // 带调度预算保活，交给 owner 安装事务。
```

Theme/Motion/Loading 消费者使用 payload 时必须保留发布输出。Candidate() 用于检查类型、
身份和诊断；不能复制内部值后提前释放预算。手动复制 domain 或 content lock 属于调用方
自己的额外内存，本接口不能追踪任意外部 C++ 复制。

## 2. 来源注册与 Preview 隔离

FrontendSourceCatalog 是可信 Host 的 C++ 注册描述，目录与只读文件包使用不同 variant 类型。
每项指定 Provider ID 和已由可信调用方解析的绝对位置；模块清单使用 Provider ID 和规范
相对路径。不扫描目录、不猜测入口，不将 DSL import 直接当成任意绝对文件名。

本接口提供目录与文件包工厂。它不是应用可直接提交的 JSON/wire schema；包清单由
launch typed DTO 校验，再由独立 SDK 桥转换为注册描述。可选 package_root 指定可信
包根；任务获准预算后 canonical 各注册位置并拒绝越界，再建立上下文。内嵌/内存 Provider 已具备
retained 计数，尚未增加把大块内嵌字节放入任务队列的工厂。

每个入口提供自己的注册闭包。ModuleIndex 冻结仍校验全部已注册清单，因此不能把 Master
专属注册强行放入 Preview。Preview 不读取 Master、layout、critical 或 deferred 文件。
Loading 返回 LoadDefinition 后才由后续调度读取布局/组件，不能在 Preview 时预读。

## 3. 预算口径

| 部分 | 默认额度 | 生命周期与用途 |
| --- | --- | --- |
| 小请求 | 每项最多 64 KiB | 排队前检查；最多 16 个 Provider、64 个模块；受共享队列 128 项门槛约束 |
| 来源上下文 | 8 MiB | Provider、索引记录和模块清单快照；可收紧，最大 16 MiB |
| 候选结果 | 32 MiB | typed payload、内容锁、去重 receipt 和结果元数据；可收紧 |
| 编译工作空间 | 64 MiB | JSON/AST/IR/展开/索引临时存储的准入估计；当前允许 64–128 MiB |
| 发布复核工作空间 | 32 MiB | 逐个来源重新读取/摘要；另预留一次结果额度 |

准备任务预留“小请求 + 来源额度 + 结果额度 + 工作空间”，默认约 104 MiB，不能用
SourceBytes 或 1 MiB 单文件限额代替。发布任务预留“结果额度 + 32 MiB”；原输出同时保持
原 retained lease，交接时相同候选可能被保守重复计入。

SourceBlob、全部内置 Provider、ModuleIndex、ModuleContentLock、domain、FrontendCandidate
统计逻辑 owned storage：对象、容器 capacity、字符串、map/shared bookkeeping；共享
图片/receipt 可能重复计入。文件包计 FD 对象、路径和索引，不把未读取的磁盘 payload 当内存；
内嵌包额外统计完整 owned bytes。来源上下文每次加入模块后检查额度。

这是调度准入和持有内存的逻辑统计，**不是** malloc 高水位、RSS 精确值或系统硬内存隔离。
64 MiB 编译工作空间尚待实机成本测量校准，不宣称 parser 每次分配均由 allocator 实时扣款。
各阶段原有节点/深度/字节限额继续生效。共享预加载 SDK Catalog、共享库、驱动映射与调度器
本体是会话基础内存，不能由本任务统计推断整机占用。排队请求在 active lease 前已存在，
按小请求与全局 outstanding 上限单独有界。

## 4. 当前范围与后续

D7b1：来源注册、两阶段任务、来源/结果持有计数、取消/失败/预算和队列后来源变化验证。
D7b2a 已补齐 [Slot typed lowering 与发布结果组合](DSL_FRONTEND_COMPOSITION.md)。
FrontendTaskOutput::Layout 与 View 一样只允许访问已发布结果，并持有原输出租约。
ProviderContexts 记录可信注册位置与 Provider 类别的摘要，随发布结果保留并计入持有
内存；它是运行时上下文身份，不是版本或可移植内容锁。组合拒绝相同 Provider ID
对应不同注册位置，以及不同资源包容器快照；共享注册目录仍需由包入口解析成规范路径。

生产 Host 已通过 D7b2b 接入 frontend DTO、可信包根、Preview/Master 和 critical/deferred
调度；七个应用与 starter/Skill 已同步迁移，不增加旧 parser 失败回退。小单元使用明确
的 4 MiB 来源、16 MiB 结果与 64 MiB 工作空间额度，默认预算内双任务准入已验证。
随后 D7c 收束主题/动效、共享系统面板与作者工具，删除相应旧入口。

## 5. 本批验收

WSL GCC14 ARM64 全量构建完成，246 个 ELF；专项 Pi 测试与 WSL 全量构建并行，
最终相关原生 62/62 通过。覆盖两阶段任务、预算准入/释放、取消、混合来源、Preview 隔离、
排队后内容变化与失败保留；四类候选的持有统计随 D7a 相关回归一起通过。
81 个部署文件、150,768,082 字节整轮前后校验一致；详细证据与源码绑定见
[实施计划第 22 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#22-d7b1预算内来源创建与候选发布任务)。
本批未替换正式桌面，不是 Wayland/GPU、视觉或 FPS 验收。
