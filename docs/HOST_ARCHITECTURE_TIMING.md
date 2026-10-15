# Host 分段计时与架构判断（2026-10-15）

后续实施与验收见[Host首轮实现](HOST_IMPLEMENTATION_VALIDATION.md)；本文保留改造前计时依据。

## 结论

本轮证据支持保留 WM/Host 职责分工、UI 单线程拥有可变 Scene、渲染线程消费不可变
数据的基础模型，但 **Host 内部确实存在需要改契约/数据流的架构问题**：

1. 输入批次确认与完整像素候选准备绑定，昂贵构建发生在绘制机会约束之前。
2. 小范围面板事务仍同步重建/验证整个 owner Scene，造成不可中断的 UI 长任务。
3. 不可变绘制内容的校验、资源收集和消费反复展开子树，原生子 surface 准备还丢失
   跨次绘制状态复用。保存不可变对象并不等于实现了增量流水线。

如果目标是在这一设备/负载上维持接近一帧的交互响应，继续沿用上述路径、只调整容器
或增加线程数量不足以达标。以60Hz的16.67ms为参照，实测单次反馈准备已超过数帧预算。
这不等于整个框架方向失败，也不是所有设备/应用的性能上限；应先修正这些局部架构边界。

## 固定输入、测试与测量边界

生产 WM 为 `291557f`，外部系统 wlroots；基线标签 `host-analysis-baseline-20261015`
指向文档状态 `e1cfe4c`。完整267 ELF、manifest、CMakeCache均验证未变。没有修改生产
Host/WM代码。诊断在仓库外用GCC14编译23份源码镜像和观察器，复用生产静态库；与同源、
同编译选项、无观察器的工作负载对照。使用真实Notepad业务模块、Square Light、DRM/V3D。
这是实际Host核心的测试入口，不是整个正式桌面或多应用压力验收。

完成4轮开合成本会话（生产→诊断→生产→诊断）和3轮持续移动会话（生产→诊断→生产），
每轮仍验证cold、warm10、idle、live更新及关闭恢复。持续移动共720次虚拟输入；每轮两段
各120次、8ms间隔，跨工具栏按钮与内容区域，后一段同时进行了18次文本更新。

三份trace共271,178条span，丢失/时钟错误/未登记线程均为0，嵌套/self及线程关系检查通过。
观察器先通过本地正常嵌套、错误时钟、缺失父span、容量溢出拒绝等7项检查。Pi七轮均
通过会话/进程回收、VT/seat恢复、payload和系统依赖核对，实际maps均为系统wlroots。

计时以线程CPU与monotonic wall分开；同线程使用self避免嵌套相加，跨线程CPU不能相加
预测elapsed。WM整数age、Host事件排队、Render/Swap wall、屏幕呈现不是同一个指标。
没有测量USB到光子的完整延迟，也没有将呈现数/整段时长称为稳定FPS。

供电端点仍混合0/5，沿先前有限RAM授权测试。没有调整Pi电源策略；不声称健康供电或
跨x86/其他ARM验收。Square隔离了客户端工作，新的Glass全桌面交互分析仍待补充。

## 生产对照与插桩扰动

同一warm10窗口：

| 版本 | elapsed s | Host Pump线程 CPU ms | 客户端进程 CPU ms | WM进程 CPU ms |
| --- | ---: | ---: | ---: | ---: |
| 生产前 | 5.864 | 2211.490 | 2667.294 | 480 |
| 诊断1 | 6.080 | 2396.741 | 2867.620 | 450 |
| 生产后 | 5.828 | 2249.331 | 2711.975 | 450 |
| 诊断2 | 6.064 | 2391.181 | 2863.972 | 460 |

观察器下elapsed增加约3.4%–4.3%，Host CPU增加约6.3%–8.4%。不将诊断绝对时间当成
无扰动生产值，也不按统一比例扣减单个span。持续移动的Host内部排队分布仅在诊断版
取得，生产前后验证同样的事件发送和内容更新；没有无插桩的逐事件延迟分布。

## A. 输入确认与昂贵准备耦合：优先修正的帧调度契约

`ClientApplication::Impl::ProcessRenderEvents` 消费一批有序窗口事件后，先调用
`PublishFramePacket`，再发送 `UiEventsProcessedCommand`。Layout未决时还会在处理后续
事件前发布。现有顺序用于避免旧像素抢先越过输入处理屏障，不能简单删除。

在持续跨控件移动期间，按FramePacket sequence匹配实际消费和root Render：

| 诊断段 | 发出motion | 完整候选/Scene Build | render线程取走候选 | 用于root Render的候选 | Host Pump CPU ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| 只跨控件 | 120 | 140 | 140 | 29 | 857.768 |
| 跨控件+18次内容更新 | 120 | 118 | 118 | 14 | 877.482 |

第一段139/140次Capture的调用链是 `RenderEvents → PublishPacket → CapturePacket`，
第二段111/118次也是这条链；两段所有Capture都要求像素候选。第一段Capture累计
803.660ms CPU，后一段757.271ms；这些包含Build等子工作，不能重复加总。

没有在命令队列丢弃这些候选：它们全部被取走。大量候选没有用于后续root像素绘制；
其中状态/输入几何仍可能必要，不能把111/104个差额直接叫作可删除帧或收益。证据说明
**昂贵像素准备的合并位置过晚**。扩大队列不能收回这些已经花掉的CPU。

实际motion（WindowEvent variant 3）按共享输入序号匹配到UI handler：

| 诊断段 | 匹配motion数 | 排队p50 ms | p95 ms | p99 ms | max ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| 只跨控件 | 111 | 1.842 | 5.376 | 6.559 | 6.988 |
| 同时更新内容 | 99 | 2.947 | 11.067 | 17.296 | 19.012 |

这里排队起点是render线程的事件入队函数入口，终点是UI handler入口，包含很短的入队
开销。111/99不是发送总数；trace分别记录119/120个motion入队，第一段还含进入事件，
且已有motion尾部合并语义。没有把未逐一处理的motion当作trace丢失或凭空补齐分布。
第一段111个匹配motion均改变像素revision，证明跨控件确实触发了视觉状态变化。

开合warm10中150个候选也全部被消费，Capture结束到render消费入口的p99仅0.139/0.138ms。
目前不支持把队列通信/线程切换本身作为主要瓶颈。

## B. 同步全场景事务：明确的长任务来源

两次诊断均有10个反馈candidate，每个Build两次。`ShowOwnerFeedback` 创建全owner
ReplacementBlueprint与Scene，先PrepareDetached，再ProjectFeedback测量/换行/改绑定，
CommitRegions又构造期望结构、遍历对应关系、同步运行状态并ValidateCandidate。

两次ValidateCandidate不是无条件相同输入：中间改变了反馈文本/可见性，提交还同步
popup、scroll与资源状态。因此直接去掉第二次验证会破坏正确性。

| warm10阶段 | 次数 | 诊断1 CPU ms | 诊断2 CPU ms | 说明 |
| --- | ---: | ---: | ---: | --- |
| ShowFeedback | 10 | 595.698 | 581.340 | inclusive，所有调用wall都超过16.67ms |
| CommitRegions | 10 | 249.183 | 248.131 | inclusive，最大wall26.551/25.305ms |
| CommitRegions本身 | 10 | 177.610 | 175.125 | self，不能把整个事务都归给Build |
| 两次ValidateCandidate | 20 | 183.070 | 175.948 | inclusive，全部属于同10个candidate |
| ConstructScene | 10 | 66.655 | 63.007 | 构造函数体，不含传入blueprint表达式 |

最慢ShowFeedback wall为76.308/60.359ms，CPU为76.254/60.356ms，主要是线程正在计算，
不是poll休眠。第一轮最坏事件等待89.634ms，其中嵌套ShowFeedback覆盖76.169ms；第二轮
最坏75.509ms，其中ShowFeedback覆盖60.246ms。对应事件是子surface取消/焦点，不能把
它们叫作鼠标motion。两轮按钮事件最大仅0.768/0.459ms，说明并非所有输入都慢。

若仍在同一UI回合里完成全场景候选构造、两次完整准备、完整结构比较与提交，这个负载
下无法保证一帧内处理后来到达的事件。仅减少第二次Build也不够：CommitRegions的self
成本已经占其大部分。

## C. 全量快照与递归内容反复展开：增量边界未落实

每轮warm10中有200次CaptureResolvedSnapshot，快照容量均646个节点槽位；该指标是
nodes_.size，不冒称646个可见节点。累计CPU346.934/348.563ms。另有30次root/popup
快照复制约25.168/26.097ms，未给所有分配/深拷贝逐字节计数。

每轮约45,300次PaintCommandView展开，跨线程CPU528.628/531.226ms；其中UI线程
44,600次，占416.587/419.280ms。单次普遍很短，问题在重复次数。诊断1来源：

| 父阶段 | 展开次数 | 展开CPU ms |
| --- | ---: | ---: |
| DisplayList构建 | 43,860 | 322.539 |
| SamePaintCommands | 580 | 75.395 |
| CollectImageUses | 180 | 24.843 |
| 其他校验、损伤、Render消费 | 680 | 105.851 |

`DisplayListBuilder::Emit` 为节点建立内容组合；`PaintContentPool::Publish` 对新内容先
ValidatePaintCommands，再CollectResources，两者都会展开内容。父内容变化时，已有子
内容也会被重复遍历。源码表明成本随受影响子树和祖先层次叠加；本轮没有做规模梯度测试，
不将其武断标成实测O(N²)，也不把所有展开CPU都视为可省。

`PreparePopupSurfaceValues` 每次复制源快照、保存resolved_layout副本，再
`RenderTreeBuilder::Build(snapshot)`；没有传前一棵RenderTree，默认新建PaintBuilderState。
existing previous主要用于layout复用，不能带来同等绘制内容复用。每轮60次子plan准备，
inclusive CPU499.992/525.567ms，而child Render只有20次；Composite-only的30个packet
仍消耗约187/193ms wall。状态/几何准备有正确性作用，应分离其失效条件，而不是跳过整个
过程或将所有仅Composite候选直接丢弃。

## 分阶段实施方案

### P1：输入状态提交与像素准备解耦

- 保留UI线程依序处理输入、业务动作、焦点、cancel和输入几何。区分“事件已处理的
  state revision”“输入几何可用revision”“当前必须呈现的pixel revision”。
- 将render端的输入确认从“已经得到完整FramePacket”改成可验证的状态提交：知道更高
  pixel revision待准备时，立即废弃旧候选的绘制资格，等待匹配的新候选，防止旧像素越过
  输入屏障。不能只提前发送当前UiEventsProcessedCommand。
- 把昂贵Paint/DisplayList准备放到真实绘制机会之前合并，最多保留一个待准备的新版本；
  命中仍使用已提交像素对应的InputSnapshot，不提前采用尚未提交的live几何。
  几何确需先计算时只计算必要几何，不能把全量Paint当输入命中校验的前提。扩展现有
  frame-opportunity机制到普通交互，不只处理动画。提交最终状态与停止动画仍须闭合。
- 按内部当前契约同时迁移两端，保留UI load、worker、configure、popup lifetime及资源
  generation检查；无需产品/API版本升级或旧协议兼容层。

验收：持续运动/内容更新、按钮有序处理、release/cancel、modal焦点、resize、最终动画帧、
老candidate失效、state-only更新、资源失效和提交失败；证明重准备次数减少且输入几何/
像素对应正确，不能只看队列长度或更低CPU。

### P2：区域事务改为“准备结果 + 有界原子提交”

- 将全owner blueprint重建改成明确的受影响region/祖先依赖；复用未变结构与已解析模板。
  区分结构/协议合法性、最终绑定的布局准备、提交时状态冲突检查三类职责。
- ProjectFeedback依赖最终布局测量，允许必要的测量→文本调整→最终计算，但不应每一步
  都构建未使用的完整DisplayList。准备结果携带主题、viewport、绑定、资源与基础revision。
- 可耗时的不可变准备分预算推进或交给现有准备worker，使用独立shaper/资源上下文；不能
  把live Scene交给后台线程。owner提交仅检查依赖仍有效并原子替换，冲突/取消丢弃准备结果。
- 几何、输入、像素必须来自同一最终样本；失败保留旧有效状态，不通过删除校验提高性能。

验收：未变区域不参与全量重建；取消/连续事务/过期结果/主题和资源变化无错误提交；统计
owner最长连续计算，而不是只统计总CPU。具体UI预算按目标设备定义，以60Hz为例需给
渲染及调度留余量，不能把全部16.67ms都用作单次UI事务预算。

### P3：持久绘制状态与按代次验证的派生数据

- 每个原生surface lifetime保留RenderTree/PaintBuilderState，绑定父子几何、主题、字体、
  资源和内容身份；有界持有，关闭、失效、renderer丢失后明确回收。
- 新建primitive内容时校验；组合节点复用已验证子内容的资源/范围等摘要。需要完整展开的
  消费者可共享与不可变内容绑定的派生结果。输入边界仍完整验证，不能信任外部随意构造的
  shared_ptr或仅凭指针相等跳过资源generation检查。
- 快照先减少重复获取和无关子树复制，再考虑结构共享/增量更新。保留统一坐标、clip、
  opacity和输入几何规则，不新增应用名/控件名特判。

验收：像素与damage等价、局部变化触发范围、复用命中/失败、资源预算与峰值内存、长期
开关窗口及renderer失效；补多节点/深树规模梯度与其他平台验证。

## 不应据此采取的调整

没有证据支持合并WM与Host、去掉独立dialog surface、把UI可变状态交给多个线程，或
通过放宽输入/像素屏障解决延迟。也不先扩大队列、全局关闭验证、添加不受限快照缓存。
本轮没有建立纯GPU时间线；RootRender wall长尾还可能包含驱动/同步等待，需要单独归因，
不能借本轮CPU证据宣称GPU侧已完全解决。

P1/P2需要先写清状态机与依赖失效规则，再逐阶段提交，完成一组后统一原生测试。WM保持
固定基线，Host生产策略尚未改动；本轮完成的是计时、归因与可实施的架构调整方案。

## 证据入口

全部脚本、源码镜像、编译/链接参数、原始报告及trace：
`/home/ss/build/prism/validation/host-architecture-20261015`。

- `summary.json`、`critical-path.json`：两次warm10细分及长事件等待的重叠span。
- `hover/summary.json`、`hover/flow.json`：motion分类、输入序号及候选到实际Render的匹配。
- `tooling/out/build-record.json`、`hover/build-record.json`：诊断构建来源与哈希。
- `BUILD_CHECK.json`、两轮`ROUND_CHECK.json`、`FINAL_CHECK.json`：完整产物及结果检查。
- `captured.tar.gz`、`hover/captured.tar.gz`：原始证据，初始完整构建和WM历史基线保留。
