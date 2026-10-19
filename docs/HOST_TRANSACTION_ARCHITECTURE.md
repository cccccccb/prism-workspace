# Host 事务架构：规模验证与重构决策

## 决策

2026-10-16，本轮采用“先验证确定方向”，生产架构尚未改写。保存
`host-transaction-scaling-baseline-20261016`（1846121，生产874e9d9），提交
`9c50237`增加独立参数化原生probe。完整构建268 ELF，原267 ELF全部字节不变。

**局部区域更新仍执行整树候选复制、交互准备、校验和销毁；现有Advance的deadline不能
覆盖最终整树处理，取消本身也会同步释放大量对象。** 这已经是可复现的软件架构问题，
无需再以几个字段的复制优化作为主线，也不能只把ShowFeedback包装为异步队列。

确定的重构方向：稳定NodeId的不可变Scene generation，加事务增量视图和依赖驱动准备；
请求接收与提交结果分开；owner线程按预算推进完整工作链，提交只发布已准备状态；
取消和旧状态释放进入有上限的分步回收。首版不直接共享当前TextShaper给工作线程。
统一迁移当前契约和调用方，不保留旧同步接口作为兼容层，不增加内部版本号。

## 重构实施状态（进行中，尚未统一验收）

基线标签 `host-transaction-refactor-baseline-20261016` 保留 d2f9e08。
第一阶段提交 `cd0e0ae` 迁移反馈请求/结果契约，生产内部版本值不变：

- SDK `SubmitOwnerFeedback` 返回 Accepted/Rejected/Busy，复制并持有请求；模块 C ABI
  返回 `PrismFeedbackAdmissionV1`，Accepted 携带请求 ID。
- `on_feedback_result` 为反馈生产者必需的结果入口；AppHost 先交付结果，再交付同请求
  动作。ModuleSession 区分 pending 与 visible；失败、取消不替换 visible。
- 每 owner 一个 pending 槽位和一个预留结果槽位；未交付终态时返回 Busy。此实现不隐式
  supersede pending；Superseded 是结果契约中的显式状态，尚无默认替换策略。
- SDK 在 Pump 内推进反馈，接收调用不再构建 Scene。**当前推进仍调用旧的整树提交，
  不能认为 CPU 尖峰已被消除；这只是接口迁移阶段。**
- 旧请求动作等待交付时暂停新请求发布，避免结果更新 visible 后丢弃旧动作。pending、
  结果或动作存在时禁止无限 poll 等待。结果 Committed 不替代原生 adoption/TTL 屏障。
- 记事本及 fixture/probe 消费者已迁移；补 pending/visible 并存、Busy、取消、重复终态、
  旧动作先于后继发布等用例。新增及迁移用例尚未运行，不能标记通过。

### 第二阶段：Scene 事务接口迁移

基线标签 `host-transaction-interface-baseline-20261016` 保留 3d52763。本阶段完成接口与
身份迁移，**尚未实现完整不可变 SceneGeneration/局部 overlay**，不能将接口完成描述为
局部事务算法已经完成。具体变化：

- 推进入口改为 `Scene::AdvanceRegions(transaction, max_nodes, deadline)`，用
  `Scene::IsCurrent` 检查 scene/revision。事务队列保存 source/parent 的 NodeId，不保存
  live Scene 指针、live Node 指针或弱生命周期标记；live 节点只在 owner 单次调用中解析。
- `RegionTransactionIdentity` 包含 scene、revision 和预留 node_generation；状态显式为
  Preparing/Ready/Failed/Consumed。Ready 表示节点构造和交互准备完成，**不表示**布局、
  绘制校验和发布计划均已完成。第三阶段需要继续细分这些处理阶段。
- 删除 `Complete()` 及生产同步 `MountRegions/ReplaceRegions`。未 Ready 的布局/提交
  明确失败，不再隐式构造整树。同步测试驱动移到 `tests/support/region_transactions.hpp`，
  不安装进生产包；预算 probe 仍直接按 deadline 调用 owner 推进。
- 删除公开的 `const Scene& Preview()`，改为有限的只读 RegionId/RegionMounted/文本
  布局/dirty 查询。布局、binding、图片和输入快照投影必须显式提供匹配 owner。候选仅在
  checked synchronous shaping scope 内借用 owner 整形回调，调用结束立即释放。
- 保留节点的 candidate/live NodeId 相同；新增节点准备时就预留最终槽位及代次。提交
  不再重编号。每 Scene 为每次准备消耗一个单调递增 uint32 代次；取消、失败都不退回。
  同槽位并行候选拥有不同代次，只有当前 revision 的候选可发布；UINT32_MAX 可分配，
  后续耗尽明确拒绝，不回绕。不改变 NodeId 布局或产品/ABI 版本。
- 移除逐槽位 `node_generations_`；以 active node_count 与 Scene 代次分配器区分实际
  节点数和槽位跨度。原节点/深度/资源/绘制校验保留。候选 input snapshot 仍属于候选的
  scene 身份，即使 NodeId 已稳定也不能授权 live 输入采用。
- Host 反馈持有准备事务，沿现有 owner 节点/时间预算跨 Pump 构造；与 UI 安装共用预算，
  未就绪时保持旧反馈。取消生成终态，源 UI/场景失效不会发布过时候选。旧动作等待交付
  时仍暂停后继发布。布局、文字投影和 Commit 内部尚未分步，不能据此承诺单轮耗时上限。

新增/迁移测试覆盖：未 Ready 不隐式推进、并行/取消代次不复用、候选与发布身份一致、
owner 销毁后候选不保留整形服务、外来/过时 owner 拒绝、候选快照无输入权限、部分准备
取消、viewport 失效和代次耗尽。按统一验证要求，这些用例尚未执行，不能标记通过。

仍未闭合的成本明确保留：PrepareRegions 的槽位扫描和移除节点收集、保留节点整树复制、
Advance 末尾整树交互准备、布局/命令校验、binding/region 索引重建及同步回收。移除 live
指针借用不等同于得到不可变基础代次；当前跨轮读源仍依靠 owner/revision 检查。后续需
实现分块不可变记录与局部 overlay，再把依赖传播、校验、发布计划和回收接入预算推进。
不能将搬移工作到准备入口或 Pump 当作整体 CPU 改善。

第一阶段证据：`/home/ss/build/prism/validation/host-transaction-refactor-20261016`。
第二阶段证据：`/home/ss/build/prism/validation/host-transaction-interface-20261016`。
第二阶段只做 GCC14 ARM64 `-fsyntax-only` 接口检查、代码风格和 diff 检查；没有新完整
构建 manifest、Pi 功能/像素回归或性能结果。dev 完整基线 manifest/CMakeCache 保持不变，
没有部署到 Pi，也没有清理 Pi 目录、替换正式桌面或系统依赖。

### 索引发布迁移：稳定身份替代节点地址

基线标签 `host-transaction-indices-baseline-20261016` 保留 0a358f7。本步迁移绑定与区域
索引的存储契约：索引仅保存 NodeId，使用场景自己的节点表解析并校验 generation。
候选和 live 场景保留节点地址不同，但身份相同，因此发布可以直接交换候选的名称索引。
删除 CommitRegions 中再次遍历全节点、复制绑定名、分配 binding target vector 和重建
region map 的代码。重复区域检查仍在准备节点时执行，不减少校验。

节点指针表同样直接移交：先完成可能失败的校验及替换列表准备，进入发布后才把候选表
中保留节点的槽位指向 live 节点，然后交换节点表，不再复制整张 vector。新增节点保持
准备时身份；旧节点表及旧名称索引随候选清理，不成为新的长期缓存。

补充测试覆盖候选销毁后的绑定/区域访问、保留与新增节点共享绑定、失败提交后重试、
嵌套区域连续替换与槽位复用、旧 generation 拒绝、删除区域和绑定名。按约定这些运行
用例仍留待统一执行。当前仅进行 ARM64 语法编译、风格与差异检查；证据目录为
`/home/ss/build/prism/validation/host-transaction-indices-20261016`。

**这是消除重复索引构建的中间提交，并非完整增量索引或不可变 SceneGeneration。**
准备时仍从整树建立一次索引、复制 NodeValues；节点表发布仍处理所有保留节点，旧索引
销毁仍同步执行。布局/校验/交互及回收的整树成本也仍存在。本步没有运行 Pi，没有新的
性能数字，不能宣称已经实现局部更新 O(变更节点数) 或达到硬件瓶颈。

### 节点数据分离：属性内容共享

基线 `host-node-state-baseline-20261016` 保留 ee90409。NodeValues 的属性 map、显式属性
set、主题引用 vector 合并为 NodeProperties。副本共享内容，所有读取只暴露 const，
写入只通过具名方法；共享时仅复制当前被写节点的属性内容。新节点共享空记录，避免
CopyRegionNode 先分配空容器记录再被覆盖。属性写入、文本输入、Enabled、构造、主题
引用读取及提交均迁移；提交交换记录而不是三个容器，无历史字段/兼容包装。

该改变消除保留节点属性容器的无条件深拷贝，保留候选写入隔离。新增用例检查两个候选
与 live 的双向写入隔离、主题引用移除、显式属性及交换发布。它是节点存储边界迁移，
**尚未消除 NodeValues 其他字段、节点拓扑和布局的整树工作**，并非局部事务完成。
当前只完成 ARM64 语法及静态检查；新增运行用例留待整轮统一执行。证据目录：
`/home/ss/build/prism/validation/host-node-state-20261016`。

### 节点数据分离：交互所有权与文本投影

属性共享提交 f30983e 之后，将 editor、text_cells、control_revision、interaction 和
control_session 放入不可隐式复制的 NodeRuntimeState（拥有 unique_ptr 会话）。parent
和 state_owner 也移出 NodeValues，留在各自节点拓扑。候选复制 NodeValues 后显式投影
当前交互标记、控件修订及编辑器视图；不复制会话、命中 cells 或 undo/redo 历史。
TextBuffer::ProjectVisualState 仅复制当前文本、光标、选择、滚动与 reveal 状态。

保留节点仍拥有原 live runtime：准备期间移动光标或选择不被旧候选覆盖，已有撤销历史
也不因无关区域替换丢失。若事务确实改变文本内容，则在已完成准备后交换候选编辑器，
使绘制文本和接下来接受输入的内容一致，并退休旧文本历史。原 CommitValues 只交换
text 字符串、不更新 editor 的不一致路径已删除；提交交换不新建文本/历史副本。

最终 50 个相关编译单元通过 GCC14 ARM64 语法检查，风格/diff 检查通过。扩展消费方
检查曾发现 provider probe 使用旧 editor 字段，已迁移并重查通过，初次日志保留。
当前 dev manifest/CMakeCache 哈希不变；没有链接新产物或联系 Pi。

测试新增：投影视图完整性及无 undo/redo、双向编辑隔离、准备后移动光标、无关区域发布
后的跨事务撤销、绑定替换文本后输入和历史边界。相关运行测试仍未执行，不能标记通过。

成本边界：属性容器只在实际写入节点时分离；编辑历史不进入候选，候选命中 cells 在实际
绘制时生成。当前文本本身、缓存 style/shaped/state_values 等仍可能复制，候选仍逐节点
构造，也未获得不可变拓扑或增量布局。后续必须继续拆分布局/绘制缓存与 authored 内容，
再将拓扑和依赖处理改为局部事务；不能凭本步减少复制对象就宣称整树复杂度已消除。

### 布局缓存分离：独立几何与只读整形结果

基线 `host-layout-state-baseline-20261016` 保留 12fb1b0。NodeValues 不再包含 bounds 和
ShapedText，节点独立持有 NodeLayoutState。候选显式复制布局缓存：几何是独立值，
整形结果用 shared_ptr<const ShapedText> 共享；滚动只平移该 owner 的 bounds，不修改
共享 glyph。重新布局生成新的只读结果，提交交换布局状态，不再逐字段搬移 glyph。
空整形结果不创建每节点堆对象；非空结果增加一个共享所有权分配，实际净收益待统一
验证，不能把减少复制直接等同于整体 CPU/RSS 改善。

新增缓存共享、候选重算隔离、独立平移、交换发布及清空用例；既有布局失效、候选校验、
滚动、弹出层与输入几何用例继续作为统一验收门槛。整树节点构造、Snapshot 内容复制、
布局遍历以及轮廓/状态样式处理仍存在，当前没有实现完整不可变拓扑或局部事务算法。
证据目录：`/home/ss/build/prism/validation/host-layout-state-20261016`。

### 布局快照用途显式化

2494f77 完成节点布局缓存分离后，将私有 CaptureResolvedSnapshot 替换为带显式
SnapshotMode 的 CaptureSnapshot，迁移生产和测试消费者，不保留旧包装。ForLayout
只携带布局输入与几何等必要状态，不复制即将被覆盖的旧 ShapedText；Build 根据
Dirty::Layout 选择模式，ResolveLayout 固定使用 ForLayout。Resolved 保留整形结果，
用于仅重绘与无布局/绘制失效的弹出层元数据更新，保留原编辑器字形/选择/光标复用条件。

布局仍通过原 LayoutEngine 计算，编辑器视觉仍通过 PrepareTextVisual 生成；没有以缓存
替代有效性检查，也没有按设备、应用或主题分支。隐藏节点的布局输入不携带旧 glyph，
再次显示仍依赖原布局失效重新计算。新增用例检查布局输入无旧 glyph、重新计算与已解析
结果一致、修改文本后旧快照不变，以及只改颜色保持布局计数和整形结果。

最终 50 个相关编译单元通过 GCC14 ARM64 语法检查，风格/diff 检查通过；初次 tooltip
probe 的旧字段访问已迁移，失败及通过日志均保留。dev manifest/CMakeCache 哈希未变。
本轮仍仅做静态检查；完整链接、运行回归、Pi 像素/性能对照
尚未执行。缓存共享减少了候选 glyph 深拷贝，ForLayout 去除了布局前的一次旧 glyph
复制，但快照的其他字段、整树遍历和布局仍是下一步必须解决的架构成本。

### 拓扑与节点生命周期解耦

基线 `host-node-ownership-baseline-20261016` 保留 ba3dc61。检查确认 children 的
unique_ptr 递归所有权把节点生命周期和树关系绑定在一起；无法只共享拓扑边就得到安全的
局部候选。因此本步先改存储所有权，不把共享可变 Node 指针伪装成不可变场景。

Scene 的 node_owners_ 按最终 NodeId 槽位唯一拥有节点，root/parent/children/state_owner
仅为非拥有关系。构造及候选复制统一通过 AdoptNode 移交所有权；失败的未收养节点仍由
局部 unique_ptr 清理，已收养的部分候选由 Scene 清理。节点自身的析构不再递归拥有子树。
查询用 nodes_ 保留为指针表，与 node_owners_ 同槽位对应；新增一个所有权指针/槽位的
存储成本，尚未改成不可变拓扑或持久化块索引，也不宣称内存净收益。

提交前验证保留节点身份与两侧拥有者。发布时交换保留槽位的所有权，再交换 Scene 的
拥有者表和查询表：原 live 节点及新增节点保持地址，新 Scene 拥有最终节点；候选接管
被替换旧节点和无用克隆，最后按槽位清理。没有节点从两个 Scene 同时拥有，也不通过
旧根节点递归释放。不再保留旧 children 所有权接口或适配层。

新增独立 scene_node_ownership_test：检查完整树/槽位/拥有者一致性，增长和收缩时的
槽位复用、保留/新增地址稳定、并行候选失效与取消、部分构造失败的释放，以及删除父
节点后子节点仍由 Scene 持有。弱引用验证候选和被替换节点的描述实际释放；测试源码
不安装进生产包。这些运行用例仍待统一执行。

本步只解决生命周期约束：准备仍整树复制，节点关系仍是可变的非拥有指针，回收仍在
当前调用内遍历全部槽位。后续才能将拓扑改成稳定 ID 的不可变记录，并引入有上限的
逐槽回收；不能将此次非递归所有权迁移描述为局部更新或预算回收已经完成。
最终 49 个相关编译单元通过 GCC14 ARM64 语法检查，风格/diff 检查通过。新测试仅做
语法编译，未链接或运行。当前 dev manifest/CMakeCache 哈希不变，没有部署或清理 Pi。
证据：`/home/ss/build/prism/validation/host-node-ownership-20261016`。

### 稳定 ID 拓扑记录与 Scene 内解析

基线 `host-topology-ids-baseline-20261016` 保留 10dec01。删除 Node 的 parent 指针、
children 指针数组，改为 NodeTopology 的 parent NodeId 与 child NodeId 数组。记录
通过共享所有权和写时分离保存；只提供 const 读取，不暴露可变记录引用。状态所属关系
state_owner 同时改为 NodeId。SceneConstruction 队列也改存父 ID，推进时在所属 Scene
内解析，删除队列中的父节点地址。

Node 持有所属 Scene 的运行时解析上下文；Parent/Children 是短期非拥有视图，按该
Scene 的节点表和 generation 解析 ID。这个上下文不是共享拓扑记录的一部分。候选
保留节点直接共享 source 拓扑，不再重建子节点地址数组；区域边界清除候选子 ID 记录
并添加新内容，源记录及其他候选不受影响。准备队列直接使用原记录的 child IDs，快照
直接导出 parent/child IDs，避免先解析地址再转换回 ID。

发布只交换区域边界记录。新子节点的父 ID 在准备时已固定，不再逐子节点修补父地址；
节点所有权转入 live Scene 时同步更新新增节点的解析上下文，然后接管节点表。保留
节点地址不变。旧记录可以继续持有 ID，但不赋予已删除 generation 的节点访问权限。
拓扑记录独立于 Scene 生命周期；ChildRange 仍是内部短期视图，不是持有完整场景的快照。

测试覆盖源/候选共享保留记录但解析到各自节点、变更边界分离、复制后追加/改父/清空
不会修改旧记录、记录拥有者离开作用域后快照仍可读，以及发布后解析上下文与所属 Scene
一致、旧代次不重新生效。现有所有权和部分失败测试同步迁移；尚未运行这些用例。

最终 49 个相关编译单元通过 GCC14 ARM64 语法检查（修改后的单元另行重查），风格及
差异检查通过；没有完整链接或 Pi 部署，dev manifest/CMakeCache 保持不变。证据：
`/home/ss/build/prism/validation/host-topology-ids-20261016`。

这一步建立了可共享、写入隔离的 ID 拓扑表示，并非完整不可变 SceneGeneration 或局部
TransactionView。NodeValues 仍逐节点复制，绑定/模型索引、交互准备和布局仍可能整树
处理；每次关系遍历增加 ID 解析，非空拓扑记录增加共享对象分配，净性能需要统一对照。
后续必须把节点内容读取与修改拆成基础视图和局部覆盖，才能真正跳过无关节点；不能
把拓扑数组共享当作 O(变更节点数) 的事务已经实现。

### 内容记录共享与显式写入边界

基线 `host-content-overlay-baseline-20261016` 保留 46fb900。本阶段删除 Node 对
NodeValues 的继承和直接内容字段访问；即使拿到可变 Node，Content() 也只返回 const
内容。候选的保留节点通过 ShareContent 共享记录；EditContent 在记录被共享时先复制，
随后写入候选自己的记录。所有生产访问及私有测试/probe 同步迁移，无旧字段兼容入口。
内部编辑引用只允许用于同步写入，不能跨事务准备、共享或发布保存；目前没有异步编辑者。
记录不借用 Scene，因此候选内容可以独立存活，源端后续写入也不能改变已有候选记录。

NodeId、revision、state_values 与交互归属仍由各节点持有。光标/撤销记录、控制会话保持
owner 所有；popup token/anchor 移入 NodeRuntimeState，滚动偏移和内容高度移入
NodeLayoutState，显式复制/同步/发布。关闭弹出层、退出原生 surface 及滚动状态恢复不因
共享内容增加复制分配。带轮廓的滚动在发布几何之前准备内容分离，分配失败返回 false，
不能先更新命中区域再因内容复制失败中断。

CommitValues 不再逐字段交换内容，而是交换已准备内容记录；依旧按文本是否变化处理
编辑器，保留未变文本的 live 选择/历史，并维护控件 revision。动画对比仍能读取交换后
候选保存的旧内容，state_values 不随候选记录覆盖 live 动画状态。发布前资源同步、Build
的轮廓投影以及 Slider 默认值处理只在实际有差异时写入，避免只读共享被无条件写回破坏。

新增/扩展用例覆盖：两个候选共享同一源记录、单个候选绑定写入与取消隔离、源端修改
不改变旧候选、源失效拒绝提交、源销毁后记录存活、布局/验证/发布后无关内容仍保持共享，
以及滚动几何复制与交换隔离。用例留待重构完成后统一运行，不能据静态检查声称通过。

此时内容层可以复用未变记录，但 **仍为所有保留节点创建 Node 包装、投影编辑器并构建
索引，交互校验、快照、布局、发布配对和销毁也仍遍历整树**。这不是完整的局部
TransactionView，也没有证明 CPU/RSS 的净收益；新建内容记录多一次共享对象分配及
一次读取间接寻址，写时分离仍以整份 NodeValues 为单位。下一步应移除无关节点包装的
物化，并将校验/布局依赖及发布计划纳入可推进阶段，不能继续把字段共享视为最终算法。

本阶段 50 个相关编译单元通过 GCC14 ARM64 语法检查（最终修改的单元另行重查），
代码风格和差异检查通过。完整链接及 Pi 原生/像素/性能验证继续留待统一验收。当前完整 dev 输入保持原样；证据目录：
`/home/ss/build/prism/validation/host-content-overlay-20261016`。

### Scene 解析上下文与只读访问边界

基线 `host-scene-view-baseline-20261016` 保留 b36933d。内容共享之后仍不能直接让候选
读取基础节点：旧 Node 内的 Scene 指针会把 Parent/Children 遍历带回源场景，而且
const Scene::Find 也返回可写 Node。本阶段删除 Node::scene 和节点自带的关系解析方法，
由选定 Scene 显式解析拓扑 IDs，发布时不再逐个重绑新增节点的 Scene 指针。

Find/Parent/Children 只返回 const Node，非 const Scene 的读取也不会隐式选择写入口。
EditNode/MutableChildren 是明确的写入口；查找与遍历目前仍使用已有节点表，尚无懒构造。
NodeRange 只借用拓扑 IDs 与解析上下文，不拥有冻结场景，也不能跨表替换/回收保存。
传入关系记录应属于同一逻辑场景的有效源或候选视图；这不是任意独立 Scene 之间的合并
接口。子孙查询先在选定视图按 NodeId 重新解析起点，再沿该视图的父关系判断；被替换的
旧 generation 不会因原节点仍活着而重新进入候选树。

源/候选配对和资源投影显式传入目标 Scene，双方分别解析各自子节点；候选新增节点收集
也在候选视图中完成。焦点顺序、选项查询、删除节点收集、轮廓准备等纯读取路径改为
const 节点；布局写回、状态绑定与输入修改显式进入写路径。无变化的属性、Enabled 和
Gesture 设置先完成只读判断，再请求可写节点。Slider 默认值移到构造阶段初始化，
ValidateSliderTree 改为 const 校验，不再为了验证而申请写入；保留原 domain/part/数值检查。

新增编译期约束检查可变 Scene 的 Find/Children 仍返回 const 节点，以及 const Scene
不能调用 EditNode。运行用例新增同一保留关系记录在源/候选中解析到各自节点、反向遍历、
被替换 generation 拒绝读写解析、候选修改隔离与发布后父子关系，以及 Slider 默认值/
只读校验/共享保持。既有所有权、tooltip 与 native probe 的私有访问同步迁移，无兼容包装。

本阶段仍不是完整不可变 SceneGeneration 或局部 TransactionView：Node 包装和运行时
状态仍由各 Scene 拥有，内部节点表还有直接访问，准备、校验、布局及发布配对仍可能
整树处理。此步封住的是关系解析和查找接口上的隐含源场景/写入依赖，不能据此声称已跳过
无关节点或取得性能提升。下一步需以独立持有的基础记录表和候选覆盖表实现读写选择，
并处理 owner 运行时状态投影及有预算的准备/发布，不借用可变 live Node 作为冻结基础。

49 个相关编译单元通过 GCC14 ARM64 语法检查；最后调整的无变化写入口另行重查。
风格及差异检查通过，dev manifest/CMakeCache 保持不变。新增运行用例、完整链接及 Pi
像素/性能对照仍留待统一验收。证据：
`/home/ss/build/prism/validation/host-scene-view-20261016`。

### 内容基础页与事务覆盖页接入

基线 `host-record-table-baseline-20261016` 保留 9f78bf8。本阶段将 Node 自带的内容
shared_ptr 替换为 Scene 拥有的 NodeRecordTable：按稳定 NodeId 查找，先读覆盖页，
再读冻结基础页。Fork 只复制页引用，不复制内容记录，也不持有源 Scene、Node 或上级
事务表；写入先分离共享页，再分离实际修改的记录。独占的封存页可以直接恢复写入，
避免普通 live 更新重复复制。页大小是通用存储粒度，没有设备、主题或应用分支。

区域准备在创建候选时冻结内容表，排除被替换子树的旧记录，并封存清理后的页面，
避免取消中的候选继续保留这些无用内容。保留节点包装直接按身份读取候选表；新增节点
使用提前分配的最终 NodeId。Node 借用所属表，候选不借用 live Node 内容所有权。

区域发布、绑定预检及主题更新均提前准备变化记录的可写槽位。保留节点只交换变化记录，
新增记录发布到 live 表并重绑其 Node 的内容表，删除按完整 generation 判断，不能清掉
同槽位的新节点。旧节点动画清理提前到记录替换之前。内容表发布操作不分配；这不表示
整个 CommitRegions 已无分配，动画、输入协调及旧对象回收仍需后续拆分。

新增测试覆盖页内/跨页共享、多个候选隔离、源表销毁后的独立读取、记录复制失败、
独占封存页复用、跨身份交换、槽位复用和旧代次删除保护。相关运行用例随完整重构统一
执行；本阶段仅做 GCC14 ARM64 语法、风格和差异检查，不把静态通过当作运行通过。
证据保存在 `/home/ss/build/prism/validation/host-record-table-20261016`。

这一步只完成内容记录表接入。候选仍构造全部保留 Node 包装，运行时状态投影、索引、
校验、布局、发布配对及回收仍有整树工作。Fork/Seal 仍扫描页引用，排除子树仍同步处理；
尚未获得完整增量 TransactionView 或有预算的生命周期。下一步应将保留节点访问接入
按需视图，并拆分运行时投影与增量准备，随后统一检查分配、CPU、RSS 和输入长尾。
此时不能宣布性能收益或已接近硬件瓶颈。

### 按需可写节点与候选只读投影

基线 `host-node-views-baseline-20261016` 保留 151f059。本阶段把区域候选的保留节点
注册为独立只读投影，使用稳定地址的分页存储，避免每个只读节点都单独申请可写 Node。
投影包含候选自己的拓扑、布局和运行时视觉状态，内容通过候选记录表解析，不借用源
Scene/Node，也不复制 live 输入会话、编辑历史和命中单元。根、替换边界及新增节点直接
拥有可写节点，其余节点首次 EditNode 时才创建可写实例并更新索引。

节点索引改为 const Node 指针，纯读取、父子解析和完整结构校验不隐式提升节点。
图片完成、轮廓回填、Enabled 更新及滚动恢复的写路径显式调用 EditNode。
交互所属关系绑定只在 owner/decorative 改变时提升；状态规则求值仍按需要进入写路径。
提升先完成投影复制和所有权登记，再发布索引，分配失败不会替换原读指针。原投影继续
存活到候选回收，防止短期读引用悬空；取得可写节点后应通过 Find 重新读取当前局部状态，
不能把旧读指针当作持续更新的节点句柄。内容表本身仍随该候选的写入更新。

所有权测试新增跨页读取不提升、无变化设置不提升、只提升一个被编辑节点、重复写入口
地址稳定、错误 generation 拒绝、多个候选隔离及源 Scene 销毁后继续读取等用例。
原区域发布/取消/槽位复用测试同步适配两种存储归属。运行用例留待完整重构统一执行；
本阶段检查 GCC14 ARM64 语法、代码风格、差异以及冻结构建清单不变，未进行链接或 Pi 测试。
证据：`/home/ss/build/prism/validation/host-node-views-20261016`。

本步是按需**可写**节点，不是完全懒构造整棵候选：只读投影仍逐节点构造，文本视觉状态
与 state_values 仍可能复制，索引仍整树登记。提升后保留原投影会增加峰值内存；页内空槽
也有空间成本。布局回填和发布配对目前仍会提升大量乃至全部保留节点，不能把这些成本
仅推迟到提交后就宣布优化完成。后续应先让发布计划消费只读投影与实际修改集，移除为
配对而无条件提升，再缩减布局写回、状态投影及索引的无关工作，并接入预算回收。
最终 CPU/RSS/输入延迟仍以统一 A/B 为准。

### 只读发布配对与差量写入计划

基线 `host-region-publication-baseline-20261016` 保留 15db204。区域发布的配对改为
live 可写节点与 candidate 只读投影；遍历候选不再调用 MutableChildren。同步动态图片、
滚动和 popup 状态时，仅差异节点取得可写实例。候选校验之后，发布计划按 NodeId 重新
解析候选地址，避免绑定/布局已经提升节点却仍使用配对时的旧投影。

发布计划比较内容记录身份、布局数值与整形结果身份、拓扑记录身份及 popup 元数据，
只有存在差异时才准备候选可写节点和内容页。内容/拓扑身份比较是保守判断，两个独立
分配但值相同的记录仍可能进入计划，不宣称这是最小差集。布局比较包含 bounds、滚动
位置、内容高度及共享整形结果，不能只用内容指针判断是否需要发布。

CommitValues 与动画协调只处理变化计划；未变化节点保留 live 地址、编辑会话和节点
revision。区域事务整体 revision 与 dirty 仍正常更新，替换边界由拓扑差异参与发布。
所有保留节点仍经过身份检查和所有权转移；未提升节点通过空候选 ownership 槽位直接
接收原 live owner，不先制造一个即将丢弃的候选 Node。预检和主题重建的配对路径不变。

新增用例覆盖大型只读保留树的配对/计划不提升、空 ownership 槽位发布、未变化 revision
保持、配对后内容与布局写入的地址刷新，以及 CommitRegions 内真实绑定引发的提升。
相关用例仅编译检查，运行与 Pi A/B 留待统一验收。检查证据：
`/home/ss/build/prism/validation/host-region-publication-20261016`。

本轮移除了“为了发布配对而提升全树”的直接原因，但配对/身份检查/所有权转移仍为
O(N)，发布计划仍需比较保留节点；有效 viewport 下的整树布局回填也仍可能提前提升
全部节点。准备投影、完整命令校验与同步回收仍未完成预算化。下一步优先细化布局回填
与输入几何写入，避免无变化结果触发节点提升，再推进增量索引和有预算的生命周期。
尚无新的 CPU、RSS、帧率或输入延迟实测收益。

### 布局回填与文本命中几何的无变化写入

基线 `host-layout-writeback-baseline-20261016` 保留 9b476cc。ApplyResolvedLayout 先通过
只读节点比较 bounds、scroll_offset、scroll_content_height 和完整 ShapedText，全部相同
则不取得可写节点。仅几何变化时保留原整形共享对象；字形索引、位置或尺寸变化均触发
必要更新。SetShape 本身也拒绝重复分配相同结果。布局计算次数和原有输入失效标记保持，
不能因为节点写回没有变化就遗漏由属性、拓扑、视口等产生的输入失效。

PrepareTextVisual 接受只读节点，先在临时数据中计算滚动、光标、选区和命中单元。
可见命中几何在已有 cells/offsets 临时数组内压缩；结果与原缓存及 editor 滚动/reveal
状态均相同则直接返回，不创建可写节点、不清空命中缓存。确有变化时才取得可写节点；
新增容量先准备，已有容量可复用，滚动期间不因每次几何变化强制重新分配缓存。
复用 SnapshotNode 输出时先清理旧选区，避免矩形累积。编辑历史和活动会话仍归 live
owner；候选首次生成缺失命中单元时仍需要独立缓存，不能复用源场景的可变缓存。

检查确认 RefreshInputStates 已仅写入变化状态，UpdateInputSnapshot 已在完整相等时
保持已有快照/version；这些语义保留。新增用例覆盖无变化回填保持只读、几何变化保留
整形共享、同尺寸不同字形、滚动内容变化、真实候选布局与输入快照读取、文本无变化/
选择变化以及多行裁剪后的偏移和缓存容量复用。用例的运行仍留待统一验收。

本阶段做 GCC14 ARM64 语法、风格和差异检查，未完整链接、执行目标测试或测量性能。
证据位于 `/home/ss/build/prism/validation/host-layout-writeback-20261016`。

仍然存在整树布局计算和快照构建；ShapedText 值比较也要扫描字形，不能声称消除了
文本 CPU 成本。文本绘制仍每次进行整形和临时数组准备，输入快照仍全量构造后比较。
下一步应按真实文本/字体/布局及交互依赖拆分准备结果和输入几何缓存，并继续缩减
只读投影与索引构造；在统一 A/B 前不宣称帧率、延迟或 RSS 改善。

### 文本基础准备缓存与交互投影分离

基线 `host-text-preparation-cache-baseline-20261016` 保留 46f5425。文本控件的基础准备
按 Scene 身份、font ResourceId、完整文本、Kind、字号和行高缓存。结果只含不可变数据：
UTF-8 字节偏移、未滚动单元位置、唯一标量整形结果、行高与内容尺寸；不保存回调、
Scene/Node 指针或历史版本链。每个节点视图仅保存当前 memo，替换时不链接旧结果。

光标、选区、padding、滚动和视口只参与投影；现有算法不自动折行，所以宽高不影响
基础单元位置。命中时不再调用整形器、不重新建立标量映射和基础 cells/offsets 数组。
投影直接扫描不可变单元并比较当前命中缓存，确有变化才回填；保留原裁剪、滚动揭示、
选区及缓存容量复用行为。输出 glyph/选区仍按本帧构造，并非整个绘制结果都被缓存。

memo 是节点视图上的显式可变派生缓存，填充它不提升可写 Node，也不改变内容、布局或
交互 revision。Node 投影可持有同一不可变结果，但 Scene 身份不同时必须重新准备，
防止不同整形服务误命中；候选获得本地结果后，后续提升仍保留该结果。构造失败不会
发布半成品或清掉旧 memo。各视图可延长旧结果寿命，缓存并非全局字节预算机制。

已核对当前 TextShaper：已有 ResourceId 不允许重新注册，ClientApplication 的 Scene
使用固定的整形服务和默认字体。Scene 的 ShapeText 契约明确同文本/字号在该 Scene
生命周期内使用同一字体服务，替换服务应创建新 Scene；这也符合既有布局缓存前提。
没有添加按应用、主题名称或设备区分的缓存分支，没有变更版本或添加兼容路径。

新增计数用例覆盖重复绘制/选区/尺寸/padding 不重复整形、UTF-8 偏移、文本/字号/行高/
Kind/font 失效、不同 Scene/服务隔离、候选只读 memo 以及失败后重试。用例仍待统一运行；
本阶段仅 GCC14 ARM64 语法、风格与差异检查，证据位于
`/home/ss/build/prism/validation/host-text-preparation-cache-20261016`。

缓存增加常驻内存，命中仍比较文本并扫描可见性/命中单元；首次准备也仍同步进行。
整树输入快照构造、布局计算、索引和回收未在本轮消除。后续应结合统一验证的分配和
RSS 结果决定缓存预算，并继续将输入几何与结构/交互身份按实际依赖分开，不宣称整体
已经达到硬件瓶颈或取得确定的帧率/延迟收益。

### 准备链显式阶段与逐节点交互校验

基线 `host-preparation-stages-baseline-20261016` 保留 bee69d7。AdvanceRegions 不再在
最后一个构造节点后直接调用完整 PrepareInteractionTree，而是继续停留 Preparing，使用
显式 phase/cursor 推进 Popup、Tooltip、Scroll、Slider、Choice、Interaction、Binding、
State 阶段。构造时登记稳定 NodeId 顺序，后续工作不持有源 Scene 或 Node 指针。

Scroll/Slider/Choice 和交互作用域的单节点规则从递归遍历中提取；同步 Scene 构造与
事务分步准备复用相同校验函数，没有两套规则或历史兼容实现。后六阶段每次处理一个
节点，所属关系上下文通过最大深度受限的祖先链恢复。完整校验先于绑定，完整绑定先于
状态解析；State 阶段使用同一时间样本，不因多次 Advance 混用不同动画采样时间。

Advance 的工作额度现在同时计数构造节点、校验节点和阶段切换；ConstructedNodes
仅报告构造数，在校验期间保持不变。每个工作单元前检查 deadline，过期调用不会偷偷
完成剩余校验；未 Ready 的投影/提交继续拒绝，任何校验失败将事务标记 Failed。
新增用例覆盖最终构造不隐式 Ready、逐节点推进、阶段间 deadline、失败拒绝提交和
校验中的取消释放；既有推进测试同步取消“一次推进必然新增节点”的旧假设。

这只是预算化准备链的第一阶段，不能认为 deadline 已约束所有长任务。Popup/Menu/
Tooltip 仍使用原有完整跨节点校验，各占一个显式工作单元；某些节点规则仍扫描直接
子节点，构造节点本身也可能处理较多属性。PrepareRegions 的排除/槽位工作、布局、命令
校验、发布及回收仍有同步整树路径。下一阶段优先拆解全局锚点索引、菜单图和 Tooltip
内容校验，再推进完整布局/校验链，禁止把粗粒度调用改名为 stage 就宣称预算已闭合。

本阶段按统一验收安排只进行 GCC14 ARM64 语法、风格与差异检查；未链接或运行 Pi。
证据：`/home/ss/build/prism/validation/host-preparation-stages-20261016`。阶段边界增加了
调度次数，不以静态检查宣称整体提速，性能和最大单次推进耗时留待统一对照。

### 全局锚点、菜单图和 Tooltip 校验推进

基线 `host-global-validation-baseline-20261016` 保留 b77e9e7。本阶段将两个整树工作单元
替换为事务内 GlobalValidation：逐槽位建立 action→NodeId/匹配数索引，再依次推进菜单行、
菜单图、根浮动声明顺序、Popup、Tooltip 和内容额度校验。索引包含完整 NodeId，不借用
live 节点指针；有空洞的槽位也计入工作额度。菜单图每步只前进或回退一条路径边，已完成
路径不重复验证。Tooltip 每步检查一个节点，按所属 Tooltip 累计 UTF-8 文本字节额度。
祖先检查仍使用既有最大 64 层限制；没有按 Pi、主题或应用配置特例。

同步 Scene 构造与事务推进共用该状态机、单节点规则和索引；绑定后的 Tooltip 校验使用
同一实现的 Tooltip 范围。旧 ValidateMenuTree、ValidatePopupTree 及递归 Tooltip 内容
遍历已删除，没有保留兼容路径。唯一锚点、菜单回退/无环、字面锚点、只读 Tooltip 与
256 字节限制保持；同时存在多处非法内容时，分阶段检测的首条错误可能与旧遍历不同。
锚点查找不再为每个声明扫描全树；有序索引仍有分配和 O(log N) 成本，不等同零开销。

补充同步/分步拒绝一致性、重复/缺失锚点、菜单缺回退与环、Tooltip 累计超限和交互内容、
各全局阶段过期 deadline 不推进、图遍历中取消和最终发布用例。这里只做静态检查，新增
用例与既有 Popup/Menu/Tooltip 原生回归统一执行，尚不能宣称运行通过或实际延迟下降。

本阶段仍不完成整体主架构：构造/局部规则内部、完整布局与绘制校验、最终发布和取消
回收还有同步路径。新索引也需纳入后续预算化回收，不能在最后一步批量析构后宣称无尖峰。
下一步继续完整布局/校验链与发布计划，随后完成回收，再统一构建和 Pi 性能/功能验收。
证据：`/home/ss/build/prism/validation/host-global-validation-20261016`；冻结 dev manifest
和 CMakeCache 保持不变，没有生成或部署本阶段目标载荷。

### 布局依赖执行状态（引擎阶段，尚未接入事务跨轮调度）

基线 `host-layout-work-baseline-20261016` 保留 dbfa431。本阶段新增 LayoutWork，对调用方
独占的 SceneSnapshot 保存执行状态，不保存 live Scene/Node 指针或整形回调。Advance
每次同步借用整形函数，按工作数与 deadline 推进；失败后拒绝继续，未完成的快照不得供
绘制或输入使用。CompletedWork 记录执行单元数，不与构造节点数混用。

- 重置按槽位推进；测量使用显式依赖栈，按子边下降、逐节点回填父节点自然尺寸，保留
  inset、spacing、不可见节点与浮动节点的处理规则。
- 摆放使用节点任务队列，不再在一个节点中递归执行整棵子树。先完成主内容，再按根声明
  顺序测量/定位浮动内容，确保 Popup/Tooltip 使用已经完成的锚点几何。
- Tooltip 几何适配使用显式栈，跨步骤保存祖先变换与子游标，继续检查文本尺寸、圆角裁剪
  和父容器边界。失败仍隐藏 Tooltip，不放宽既有可见性约束。
- 正常渲染使用的 Compute 和原生 Popup 使用的 ComputeSubtree 共用此实现；删除旧递归
  测量、摆放和 Tooltip 内容适配路径，没有增加另一套兼容算法。同步驱动使用无限时间
  预算，避免为每个单元调用时钟。Subtree 不重置无关节点。

新增几何断言覆盖自然尺寸/间距、隐藏节点、局部布局隔离、滚动范围、浮动锚点、Tooltip
溢出隐藏、零额度/过期 deadline、工作额度推进和整形失败后的禁止续跑。沿用统一验收
安排，本阶段只做 ARM64 语法、风格和差异检查，新增与既有运行用例尚未执行。

**主架构尚未收口。** Scene::ResolveLayout 仍同步创建快照并排空布局执行状态，事务/Host
还没有持有 LayoutWork 跨轮推进。本阶段是替换引擎递归的必要步骤，不能声称提交尖峰或
鼠标延迟已消除。单个宽容器的子项汇总/任务生成、单段文字整形仍是不可中断单元；快照
生成、回填、绘制命令校验、发布及回收也需继续接入。下一阶段应直接推进这些调用边界，
避免回到字段缓存优化。工作状态取消只销毁自身队列，不修改 live Scene，但队列释放尚
未接入预算化回收。

证据：`/home/ss/build/prism/validation/host-layout-work-20261016`。保留冻结 dev 构建和
全部当前证据，无新增完整构建或 Pi 载荷，没有清理受保护目录。

### 事务布局接入与 Host 反馈跨轮推进

基线 `host-layout-integration-baseline-20261016` 保留 db56e08。事务移除同步 PrepareLayout，
改为 BeginLayout/AdvanceLayout；测试的同步排空驱动只保留在 tests/support 中。反馈流程
在候选结构准备完成后启动布局，按同一 owner turn 的时间和工作额度继续推进，不再在
CommitOwnerFeedback 入口同步排空这次初始布局。

候选持有布局快照与 LayoutWork，阶段为 Capture、Compute、Apply、Done。Capture 按槽位
生成快照，Compute 推进一个引擎单元，Apply 按槽位回填。快照构造和回填提取单节点实现，
与正常同步 Scene 路径共用；不保留两套属性复制或几何写入规则。Snapshot/布局状态按
所有权次序销毁，不引用 live 节点；整形函数只在单次推进中从经身份检查的 owner 借用。

布局中间态禁止 RegionId/文本/输入投影读取、候选变更和 CommitRegions；最后回填后
才清 Layout dirty 并标记输入需要更新。每次推进检查 owner scene/revision，失败候选不能
再发布。Ready 仍表示结构/交互准备就绪，LayoutPending/LayoutReady 表达独立布局状态。
CompletedWork 统计构造、校验和布局实际执行单元；反馈及区域安装使用该差值扣除工作
额度，ConstructedNodes 继续只用于构造数量统计，不再漏计校验工作。

本次接入不等于全部发布预算已闭合：BeginLayout 的绑定投影、交互样式协调和快照容量
预留仍同步；浮动滚动偏移投影、单节点大内容、宽容器、文字整形亦有不可中断单元。
反馈文字适配后的 ResolveLayout、提交同步 live 状态后的必要布局重算、绘制命令生成与
验证、输入/效果区域以及发布/回收仍需继续拆解。不得跳过这些校验或仅凭初始布局完成
就直接发布。新快照暂存延长到事务结束，内存峰值和释放成本要纳入统一验收。

补充单步/过期额度、布局期间读取/变更/提交拒绝、live 几何隔离、候选回填和取消用例；
既有事务、文本缓存及 scaling probe 迁移到测试专用同步驱动。仅完成静态 ARM64/风格/
差异检查，尚未运行新增用例或 Pi 测试。证据位于
`/home/ss/build/prism/validation/host-layout-integration-20261016`；冻结构建未变化。

### 反馈文字适配后的二次布局推进

基线 `host-feedback-projection-baseline-20261016` 保留 508822a。反馈 pending 状态删除单一
layout_started 标记，改为初始布局启动/推进、文字适配、最终布局启动/推进、输入快照、
控件校验、Ready 阶段。标题、正文和每个动作标签各占一个工作单元；适配后的 binding
合并后重新启动候选布局，并继续使用当前 owner turn 剩余额度和 deadline 推进。控件按
动作分别检查，完成前不进入 CommitOwnerFeedback；旧请求仍可见，取消仅丢弃 pending。

移除 FeedbackProjection 包装和 PreparedRegionTransaction::ResolveLayout 同步入口，
防止候选文字适配再次绕过分批布局。正常可见反馈 resize/theme 更新仍使用 live Scene
同步路径，其文字测量/校验与候选流程共用 ProjectFeedbackText；该路径尚未改成事务，
不将其描述为已经预算化。现有隐藏反馈策略仍在最终提交时计算，未将任务作用域或应用
状态写死进布局算法，也没有删除可读性、裁剪或最小视口门槛。

新增实际 SDK fixture 用例按一个工作单元遍历投影阶段，检查过期 deadline/耗尽额度不
推进、阶段间旧反馈及 binding 不变、候选输入完成后取消仍保留旧反馈。测试仅编译检查，
没有运行；既有反馈成功、超宽文字/控件、resize/theme、接管和生命周期回归留待统一验收。

剩余同步边界明确保留：整段 WrapText、BeginLayout 内部、输入快照生成、单个控件遍历
整个输入列表、提交中的 live 状态同步与绘制命令/效果/输入校验，以及回收。这次只完成
二次布局的调度接入，不能宣称提交前绘制校验已经分步。下一阶段直接拆输入/绘制校验和
发布计划，避免为跳过校验而接受未验证候选。阶段状态与保留输入快照增加的驻留内存也
必须计入统一性能回归。

证据：`/home/ss/build/prism/validation/host-feedback-projection-20261016`。本阶段进行
GCC14 ARM64 语法、风格及差异检查；冻结构建不变，无目标运行、Pi 部署或运行性能结论。

### 绘制命令数值校验执行状态

基线 `host-command-validation-baseline-20261016` 保留 f06f282。本阶段在 contracts 层引入
PaintValidationWork：借用已经完成结构展开的不可变 PaintCommandView，按实例范围建立
已发布内容的校验跳过索引，再按命令推进数值和作用域检查。DrawGlyphRun 的头部与每个
字形分别计费，避免把最多十万个 glyph 的循环当作一个工作单元。完成后 Ready；任何
校验异常后拒绝继续推进，不会因游标前移而跳过坏命令。零额度和过期 deadline 不推进。

原 ValidateDisplayList/ValidatePaintCommands 使用相同状态机同步驱动，原数值边界、
作用域顺序和已发布内容信任条件保持，没有新增旧版兼容路径或平台特例。实例自身的
transform/opacity 等 scope 仍检查，只有已由 PaintContentPool 发布校验的内容范围可以
跳过。命令视图和源命令须在整个工作期间保持不变并存活；禁止直接借用临时右值视图，
取消工作不拥有也不销毁源命令。同步驱动不逐单元读取时钟；显式工作对象新增一次
状态分配，glyph 分步也增加调度分支，其吞吐开销须纳入统一对照，不能据此宣称整体提速。

补充单步/期限/额度、长 glyph 运行尾部非法值、失败续跑拒绝、已发布内容外围 scope
非法值、嵌套内容后非法 glyph 和取消后重新校验用例。沿用统一验收安排，只做 ARM64
语法、代码风格和差异检查，不宣称新增或既有运行测试通过。

本阶段完成校验引擎拆分，尚未将 CommitRegions 改成跨轮发布。PaintCommandView 的图
展开、轮廓单命令校验、RenderTree/DisplayList 生成、资源/效果/输入区域、live 动态状态
同步与最终发布仍有同步成本。接入前必须把展开状态和 immutable 命令载荷纳入候选所有权，
并处理校验完成到发布之间的资源/输入变化，不能仅缓存一次校验结果便跳过提交检查。
下一阶段应接入完整命令准备与校验链；本次不宣称提交延迟下降或主架构完成。

证据：`/home/ss/build/prism/validation/host-command-validation-20261016`。冻结构建清单与
CMakeCache 保持不变，无完整构建、目标运行或 Pi 部署。

### 文字绘制复用：先消除回放转换，再评估调度

基线 `host-skia-text-baseline-20261016` 保留 63fa482。当前文字由 HarfBuzz/FreeType 整形，
Skia 绘制；命令图展开是 Prism 的资源/作用域/回放处理，并非文字渲染所必需。前序逐 glyph
校验分步化只降低单次阻塞，不减少总工作，后续不再默认用更多调度状态替代重复工作审查。

实际重复路径位于 paint_replay：每条 DrawGlyphRun 每次回放都新建 SkGlyphID/SkPoint
vector 并逐元素转换。本阶段改为 PreparePaint 数值和字体资源检查通过后，使用固定 SDK
的 SkTextBlobBuilder 按原 SkFont/尺寸/坐标构造 blob，回放直接 drawTextBlob。颜色继续
来自每次回放命令，裁剪、变换、透明层和 damage 跳过仍使用原路径。空 glyph 命令保持
不绘制，缺失字体仍拒绝；不改变整形、文本布局或协议表示，也不把 Skia 类型引入 contracts。

PreparedPaint 用源 DrawGlyphRun 地址去重，同一不可变命令的重复实例共享 blob；不同
命令即使内容相等也不做未经测量的全局去重。其持有与失效沿用原 PreparedPaint 规则：
GLES 在持有同一 DisplayList owner 且 ResourceEpoch 相同时复用，源/资源变化重新准备；
借用列表的同步 CPU 调用仍每次准备，不宣称获得跨帧复用。没有新增全局常驻缓存、字体
白名单或 Pi 特例。Blob 持有相应 Skia 字体引用，源指针只作为同一准备生命周期内的键。

数值校验审查结论：PaintContentPool 已在发布时校验，后续 ValidatePaintCommands 会跳过
具有 PreparedView 的内容范围。PreparePaint 仍检查字体/图片注册，实例外围的变换与
透明度仍需要数值校验。本阶段不删除这些不同职责的检查。图展开和资源遍历是否应改为
共享结构遍历仍需单独分析，不能把换成 blob 描述为已解决展开成本。

新增 CPU 对照直接使用原 drawGlyphs 绘制，同新 Replay blob 路径比较像素，覆盖分数坐标、
透明颜色、裁剪、重复实例、重复回放对象复用、空 run 和缺失字体。既有 GLES 图回放、
损伤和缓存像素回归仍须统一执行；本轮只完成语法/风格检查，像素结果尚未取得。

收益边界：减少重复回放的数组分配/格式转换，新增一次 blob 准备和驻留成本；准备时可能
处理本轮 damage 不需要的文字，图像资源 epoch 变化也会保守重建。统一验收须同时对照
首次准备、重复回放、文字变更、资源变化、局部 damage 与内存峰值，不能仅计缓存命中。
暂不迁移 SkShaper/SkParagraph；先验证确定的重复工作收益，再决定是否扩大文字架构变更。

证据：`/home/ss/build/prism/validation/host-skia-text-20261016`。冻结构建保持不变，未进行
完整链接、运行测试或 Pi 部署，不能据静态检查声称性能/像素验收通过。

### 区域事务：显式校验接入生产提交链

基线 `host-publication-validation-baseline-20261016` 保留 6920360。本阶段完成一个调用链
闭环：反馈和区域安装都必须先 BeginValidation/AdvanceValidation，CommitRegions 只接受
相同 binding 集合、当前 owner 身份、完成校验且未失效的候选。删除 CommitRegions 内部
同步 ValidateCandidate 与 live 资源同步；直接提交未校验候选不会隐式排空准备。
测试旧同步便利调用迁移到 tests/support/CommitRegionsForTest，不放回生产兼容入口。

BeginValidation 捕获保留节点的 live 动态状态、按既有规则同步 Popup/滚动/图片状态并
投影最终 bindings；候选随后封存，公开 SetBinding/ImageReady/BeginLayout 拒绝变更。
Advance 分为 Build、Expand、Commands、Metrics、Effects、Input、Done。命令数值阶段
直接接入 PaintValidationWork，glyph 计入实际工作额度；几何按节点检查，普通同步
ValidateCandidate 与本链共用几何规则。无有效 viewport 时保留原效果数量检查。
候选持有 DisplayList、展开视图和数值工作状态，销毁顺序保证借用关系有效。

最终提交除 scene/revision/theme/font 外，还检查记录的 live Popup token/anchor、滚动
偏移和图片状态，以及候选 revision。相关动态状态即使没有增加事务 revision 也不能
绕过失效检查。区域安装发现动态状态失效后重建候选；反馈提交失败保留旧可见请求，
不把过期结果发布。校验失败可重新启动显式校验，保留原事务失败后修正重试能力，但
没有自动继续或跳过坏命令。绑定集合变化必须重新准备，不接受校验后替换参数。

生产接入：反馈增加 ValidationStart/Validation 阶段，在 owner 额度内推进完成后才进入
CommitOwnerFeedback。区域安装在 CommitInstall 调用链内推进并返回 Pending，使用同一
owner 时间/工作额度，当前 binding 集合改变则重新校验；完整 Scene 安装/Preflight 仍是
另外的同步路径，不在本阶段冒称全部迁移。构造数与工作计数继续分离。

新增显式契约测试覆盖直接提交拒绝、封存后变更拒绝、逐步骤/过期额度、binding 不匹配、
不增加 revision 的图片状态变化拒绝、重新准备后发布；反馈阶段用例同步扩展。既有区域
事务、状态、过渡、轮廓和 scaling probe 迁移到显式测试驱动。所有新增/迁移测试尚未运行，
只做静态检查，统一功能和 Pi 验收仍待主链收口。

**剩余大步骤没有隐藏。** BeginValidation 的保留节点收集/同步、binding 投影仍同步，
Build 仍包含渲染树/绘制命令生成及必要的布局，Expand 仍同步展开命令图，Effects/Input
仍同步计算区域；这些是显式可观测边界，不能把每个边界算一单位就宣称 deadline 全覆盖。
最终提交仍遍历保留节点、准备写入/索引、处理动画和输入、销毁旧状态，尚非短发布。
本阶段实际完成“准备与提交分离且两个生产消费者接入”，下一阶段需要缩减/拆开这些
大步骤并把发布所需分配前移，再完成预算回收。保留快照和命令载荷增加的驻留内存也需
纳入统一回归；本轮不声称已经解决全部鼠标延迟或达到硬件瓶颈。

证据：`/home/ss/build/prism/validation/host-publication-validation-20261016`。冻结 dev 构建
和原始证据保持不变，无完整链接、运行测试、Pi 部署或正式桌面替换。

### 发布计划前移（2026-10-16，静态检查阶段）

基线标签 `host-publication-plan-baseline-20261016` 指向 `23e3310`。区域事务在既有
Input 校验之后增加 Retained / Replacements / Slots 三段发布准备，仍由反馈和区域安装
的 owner 工作额度推进。每次处理一个保留节点、一个替换边界或一个槽位；增删集合利用
已验证的保留节点身份和槽位表生成，不再在最终提交中递归收集各区域子树。

准备阶段完成保留节点差异选择、候选可写节点准备、内容页与新增/删除页预留，并建立
增删/替换 ID 列表及提交暂存数组。跨 owner turn 只保存身份和布局快照，暂存指针保持
空值；最终 guard 通过后才同步解析地址。CommitRegions 不再建立区域名集合、不再
CollectMountPairs/CollectNodes、不再创建发布列表或调用 Reserve，新增节点的可写所有者
也已准备好。删除原同步 PrepareRegionPublication，生产路径和测试一并迁移。

页预留不是永久承诺：另一个候选 Fork 会共享它，新一轮 Seal 也会使预留失效。
NodeRecordTable 增加无分配的 IsReserved 检查；最终 guard 拒绝失去独占预留的计划，
避免写穿其他候选的冻结页。现场布局快照也进入 guard，即使未增加事务 revision 的
几何变化也不能复用旧差异选择。失败发生在可见状态修改之前，调用方沿用既有重建/
失败路径；不在最终提交中临时补分配，也不保留旧发布实现作为兼容路径。

测试扩展：九段逐工作额度/过期额度推进、准备期间旧场景保持可见、计划不保存现场
地址、冻结页被共享时拒绝发布、释放共享后恢复有效、无 revision 的布局变化拒绝。
原有按需节点和保留节点提升测试改为检查真实异步发布计划。测试源码已更新，尚未运行。

本阶段缩小的是发布前的数据整理和分配，不能声称整个 Commit 已经无分配或常数时间：
最终 guard/地址解析/交换仍与节点规模相关；动画与输入重绑定、状态目标处理、旧候选
及渲染树销毁仍同步。BeginValidation 的收集和 binding 投影、Build/命令展开及
Effects/Input 也仍有整批工作；后续主架构收口应优先处理这些边界与预算回收，统一实测
再判断哪些细节值得继续拆分。向量扩容和单节点内容成本也不是硬实时上界。

证据目录：`/home/ss/build/prism/validation/host-publication-plan-20261016`。本轮只进行
GCC 14 ARM64 语法检查、代码风格及 diff 检查；无完整构建、运行测试或 Pi 性能数据。
冻结 dev manifest/CMakeCache 保持不变，未产生需要清理的新展开载荷。

### 命令展开预算接入（2026-10-16，静态检查阶段）

基线 `host-paint-expansion-baseline-20261016` 指向 `084af88`。新增 PaintExpansionWork，
把 PaintCommandView 的递归展开改为显式遍历栈。普通命令、实例外层 scope、已准备子内容
的命令指针和实例范围逐项推进；不再把整个 PreparedView 的复制隐藏在一次 Advance 中。
已发布不可变内容仍复用其叶命令和字形数组，不重新整形、不复制字形载荷；范围继续按
绘制顺序记录每次出现的位置，维持命令/实例数量、两类深度、局部 scope 与环检查。

区域事务 Expand 阶段已消费同一 owner 工作/时间额度，只有展开完成后才能取得结果并
进入数值校验。未完成、失败、已消费的工作不能交出视图；失败后不可继续。同步消费者
也使用这一个展开引擎，以无限 deadline 完成，跳过逐项时钟读取。不存在旧递归实现的
兼容分支。完成后释放遍历栈容量，避免每份长期缓存的 PreparedView 留下深度相关的
临时遍历存储。输入图仍须不可变且覆盖工作与结果的生命期。

新增用例覆盖混合手工/已发布图、共享子内容重复出现、逐工作额度和过期 deadline、
绘制顺序及实例范围、取消重建、错误不可恢复、结果只能取走一次及空图。既有深度、
数量、非法 scope、环与字形引用测试仍适用于同一引擎。这些测试本轮只做语法检查，
运行留待统一验收；不能用同步/异步同实现对照代替既有独立预期边界和像素验收。

剩余边界：Build 及其中 PaintContentPool::Publish 仍同步调用展开/校验；本阶段只消除
区域验证 Expand 的整批阻塞，不能称为整条命令生成链均已预算化，也未减少展开后的
指针总数。容器扩容、单个复杂 scope 复制、取消时销毁输出仍可能有规模成本，新增状态
推进对吞吐量的影响要在统一实测中核对。下一阶段继续处理 Build 的准备/缓存边界与
发布后预算回收，动画/输入重绑定也未完成拆分。

证据：`/home/ss/build/prism/validation/host-paint-expansion-20261016`。冻结构建及原始
日志保留；无新展开载荷需清理，无完整构建、Pi 部署或运行性能结论。

### RenderTree 视觉载荷共享（2026-10-16，静态检查阶段）

基线标签 `host-render-payload-baseline-20261016` 指向 `15c134a`。Build 调用链检查发现：
RenderTreeBuilder 的未变化节点分支仍复制整个 RenderNode，其中 visuals 的 TextVisual
及 TextSelectionVisual 会深拷贝字形和选区数组；PaintBuilderState 随后还保存完整节点，
复制与自身图元无关的 children、presentation 等字段。这是可以直接删掉的重复数据工作，
本轮优先处理，未将它包装成另一个调度阶段。

RenderNode 的视觉列表改为 VisualContent 不可变值载荷：构建端先生成局部 vector 后
封存，消费者只获得 const span，更新必须替换载荷。旧/新 RenderTree 和图元缓存共享
同一份值；复制未变化节点不再深拷贝字形或选区。空载荷不分配共享容器。比较先检查
共享身份，再对独立载荷做值比较，不以身份不同推断像素必然变化，也不忽略字形变更。

PaintBuilderState 的 PrimitiveSource 只保存 bounds、contour 和 VisualContent，font
仍单独参与失效判断；不再保存完整 RenderNode。源 revision、children、外层 presentation
本来就不描述节点自身图元，移除的是冗余存储，不是删除它们在最终组合中的语义。
生产 DisplayListBuilder、测试参考绘制器和 fixture 一起迁移，无旧可变 visuals 接口或
版本兼容分支，也无平台、主题、应用特例。

新增用例检查共享载荷及其字形/选区地址、原载荷替换和销毁后的生命期、独立相等值、
字形变化、空载荷，以及缓存对图元无关字段/字体/bounds 的失效行为。RenderTree 缓存
命中用例检查实际复用存储。上述用例本轮只做 ARM64 语法检查，运行仍待统一验收。

限制：SceneSnapshot 中的 shaped 值、变化节点生成新视觉载荷和首次 DrawGlyphRun
生成仍可能复制字形；RenderNode.children 仍是自有 vector。Build/Publish、动画输入
重绑定与旧状态回收仍未全部预算化。共享控制块和新载荷分配也有成本，最终吞吐量、
峰值驻留和像素正确性必须在统一测试中核对，不能仅凭删除复制路径宣称帧率改善。

证据：`/home/ss/build/prism/validation/host-render-payload-20261016`。冻结 dev 构建保持
不变，无新展开载荷需清理，无完整构建、运行测试、Pi 部署或性能结果。

### 区域发布后的单批回收（2026-10-16，静态检查阶段）

基线 `host-region-retirement-baseline-20261016` 指向 `e3a0be4`。CommitRegions 原先在交换
完成后立即 clear 旧节点、索引和渲染树并销毁候选。本轮把已消费候选及旧现场 RenderTree
移交给现场 Scene 持有的一个 retired_region；提交只转移 unique_ptr，不在此处批量销毁。
旧候选不再参与查询/绘制，root 清空；其记录表在节点所有者和只读投影销毁前保持存活。

AdvanceRetirement 使用工作额度和 deadline，每单位释放一个节点槽位、只读投影页、
记录页、渲染节点或索引条目。页大小沿用通用 NodeRecordTable 存储粒度，不按 Pi 设定。
旧/候选两份渲染树均逐节点释放，绑定、区域和模型索引逐条回收。此操作不改变现场
事务 revision，不影响新树和输入身份；旧 CPU 元数据只供销毁，不延长其参与渲染的
资格，图片释放仍服从既有活动 Scene/render 资源所有权。

最多保留一批：下一次区域 AdvanceValidation 优先以同一额度清空旧批次，完成计数包含
回收工作；最终 ValidationReady 也拒绝有旧批次的发布。没有无界积累的 retire 队列。
ClientApplication::Pump 在 PublishFramePacket 后用剩余额度调用回收，已有 UI work turn
唤醒逻辑保证未完成时继续轮转；即使没有新事务也会推进。零额度和过期 deadline 均不
回收。后续全 Scene 替换、关闭或异常析构仍会同步释放剩余批次，不引入跨线程析构。

新增 Scene 用例覆盖零/过期额度、单单位推进、发布后新树可用、revision 不变、下一
事务先回收、单批接续及回收后无工作。反馈用例覆盖没有新请求时的 owner 额度回收，
并验证当前反馈保持可见；原节点生命周期测试改为显式完成退休再检查最终释放。
测试尚未运行，本轮只做静态检查。

本阶段不是完整的硬耗时保证：单个节点/索引值内的容器、页内记录、最后的 PaintBuilderState
和其他辅助状态析构仍可能有集中成本；现场记录在 PublishPrepared/RemovePrepared 中失去最后引用时仍会同步析构。准备事务
自己的布局快照、展开/校验视图，以及取消/失败候选的销毁尚未接入此路径。下一步需要结合这些剩余载荷的所有权继续收口，
不能把“主容器按单位释放”写成“所有析构均预算化”。同时保留一个旧批次增加驻留，
要在统一测试中检查连续事务、输入交错、图像生命周期、峰值内存和退出路径。

证据：`/home/ss/build/prism/validation/host-region-retirement-20261016`。冻结构建和原日志
不变，无新展开载荷需清理，无完整链接、运行测试或 Pi 性能结论。

### Build 主链收尾（2026-10-16，实现完成，性能残余已量化）

本阶段基线 `host-build-closure-baseline-20261016` 指向 `0064ba3`。范围固定为 Scene::Build
至绘制内容发布；不把其他取消/回收优化继续并入。同步 Build 与候选事务共用同一套
工作对象。候选 Build 在 publication validation 中消费 owner 额度，不再调用整批 Build。

| 路径 | 当前处理方式 |
| --- | --- |
| Snapshot 捕获、轮廓/附着轮廓准备、布局回填、presentation/文本/控件视觉投影 | 按节点推进 |
| 布局 | 复用 LayoutWork 的额度推进 |
| RenderTree | 显式可见性栈按边推进，渲染节点逐项生成，保留共享视觉载荷 |
| 绘制组合 | 显式后序遍历；图元准备、子节点组合和内容发布分阶段 |
| PaintContent 发布 | 逐命令比较、预算展开/数值校验、逐项依赖收集，最后 guard 后发布 |
| 绘制缓存 prune | 按缓存项推进，删除整批 map 扫描入口内的循环 |
| 同步 API / subtree painter | 驱动相同引擎完成，无第二套递归绘制实现 |

PaintPublicationWork 只在最后发布新内容；取消保留已发布 revision，交错修改同一内容 ID
会被 guard 拒绝。资源依赖以有序集合逐项建立，避免最终全量排序。单节点图元形成仍
可能复制长字形数组；分配、独立载荷值比较、底层 contour/shaper 调用不是可抢占操作。

仍显式保留同步边界：交互/浮层状态协调、命中几何刷新、输入快照更新、popup scroll
覆盖、最终缓存/快照交换与工作载荷销毁。它们不再被笼统写成 Build 全部已解决；
测试专用 scene_build_budget_probe 逐单位记录每个阶段的总耗时与最大单步，统一验证
根据这些数据决定是否阻塞验收。此阶段的目标是主链接通且能定位残余，非硬实时保证。

边界用例补充：PaintContent 逐额度发布、取消、不变 revision 复用、交错发布/非法内容
失败；绘制工作与独立旧版参考 painter 的顺序对照；Scene 同步/预算 Build 的结果、
零/过期额度、无变化 Build、候选取消不改变现场。probe 仅在 tests，不进入生产包。
完整构建使用 `/home/ss/build/prism/build-closure/dev`，原冻结 dev 不覆盖。
证据目录 `/home/ss/build/prism/validation/host-build-closure-20261016`；统一验证结果如下。

### Build 主链统一验证与收口判定（2026-10-16）

本轮实现 `5e52017`（增量 PaintContent 发布）与 `2ef897f`（Scene/RenderTree/Painter
共用可恢复工作对象）；`c326475`、`15f2eef` 修正统一原生回归暴露的测试契约。
区域轮廓用例显式完成候选准备；confirmation 不再以旧 512 次迭代为完成上限；
feedback 检查耗费额度的阶段与最终 ValidationReady，不要求零工作状态在调用边界可见；
文本测试将编辑控件放入合法 Box 区域容器。保留首轮失败和诊断复测证据。

主链结构收口不等于性能验收通过。预算单位可暂停，单个库调用、分配、长载荷和
少数整批边界仍不可抢占；同步 Scene::Build 仍会驱动整个工作对象直到完成。
候选事务可分步不代表所有交互绘制已异步化，也不代表整棵树的累计工作量减少。

以下是 CPU-only 合成工作负载，不能作为帧率或鼠标端到端延迟结论。Build probe 为
重叠文本节点、固定短字符串、每次一个工作单位；墙钟含 probe 观察成本，不能把
其 elapsed 直接当普通帧。最大单步包含调度噪声，有限样本不是硬实时上界。

#### 实际验证结果

GCC 14 ARM64 完整构建通过，270 个 ELF；最终测试源码为 `15f2eef`。仅四个测试 ELF
相对 `2ef897f` 改变，其余 266 个逐哈希一致，见 `elf-equivalence.json`。
Pi 最终 **71 项功能测试 + 3 项 probe，74/74 通过**，覆盖 PaintContent、参考 painter、
Scene 所有权/取消/预算、轮廓、popup、反馈、confirmation、Skia raster 等。
首轮 70/74 的失败和中间诊断结果未覆盖。代码规范检查通过，最大生产文件 694 行。
最终三个载荷的六次 begin/finish 供电读数均为 `0x0`；载荷和系统依赖前后校验通过。
所有运行位于私有 tmpfs，正式桌面、外部 wlroots、冻结 dev 构建均未替换。

两轮 Build probe，2049 节点的墙钟：

| 指标 | 第一轮 | 第二轮 |
| --- | ---: | ---: |
| 整体准备（含 probe 观察成本） | 162.06ms | 162.46ms |
| Paint 阶段累计 | 119.71ms | 120.12ms |
| Paint 最大单步 | 0.554ms | 0.573ms |
| InputSnapshot 单步 | 2.059ms | 2.037ms |

两轮旧/新事务规模 probe 各 102 行，共 408 行。下表为保留 4096 节点、高密度属性、
替换 1 叶、batch32 的 6 样本 CPU 中位数。冻结版本为 `9c50237`，它早于整个事务架构
迁移，**不能将差异归因于本轮两个生产提交**。新版本的测试驱动 `commit` 指标仍包括
BeginValidation、全部 AdvanceValidation 和最终 CommitRegions，并非只测原子发布；
其峰值单步只覆盖 AdvanceRegions，不能推广成完整验证链均小于 1ms。

| 指标 | 冻结版本 | 当前版本 |
| --- | ---: | ---: |
| AdvanceRegions 累计 CPU | 24.350ms | 29.411ms |
| AdvanceRegions 最大单步 CPU（各样本峰值的中位数） | 5.496ms | 0.814ms |
| 布局累计 CPU | 11.459ms | 18.469ms |
| 校验及提交累计 CPU | 153.331ms | 181.397ms |

结论：主链可恢复性和功能回归已建立，但累计 CPU 未改善，不能宣称性能优化验收通过。
延后回收改变了部分成本发生时机，表格也不包含最终 Scene 销毁，不能用它估算全生命周期
净收益。主架构收口后转入下面两项定点性能工作，不继续泛化拆分 Build。

#### 有限的后续工作，停止泛化拆分

1. **输入快照残余同步边界**：`UpdateInputSnapshot` 每次建立全部输入节点，逐节点回溯
   父链并重新比较整份 nodes；需将节点/边生成、差异判定与最后发布放入同一准备对象，
   原有同步入口驱动同一引擎。新快照完整以前保留旧快照，不能发布部分输入几何。
   根表面过滤、长 children 数组和最终销毁也必须计时，不能把整树比较留到最后一步。
2. **Paint 累计成本**：当前发布在多层组合中分别展开、数值验证、扫描资源依赖；每节点
   多个内容与工作对象还产生分配和状态机推进。下一轮先分别统计这些阶段的命令数、
   分配数和 CPU，再判断不可变子内容验证结果/资源集合的复用与空内容共享收益；
   保持跨边界作用域和外部非可信内容的完整校验。不能仅增加 batch 或删校验换数字。
3. **验收方式固定**：同时比较总 CPU、最长 owner 调用和取消/回收成本；再使用真实
   Host 反馈/布局/输入场景检查呈现时间线。除实测阻塞外，不继续扩张主架构重构范围。

本轮没有物理 KMS 会话、真实鼠标到呈现采样或全应用 FPS 对照；此前未完成的 GPU/native
回归项不能由本轮 CPU/单元测试清零。没有证据支持已经达到硬件性能极限。

### 输入快照与 Paint 依赖收集（2026-10-16，等待 Pi 开机验证）

基线 `host-input-paint-baseline-20261016` 指向 `a6afab3`，保留上一轮 74 项完整原生证据。
按用户要求，本轮只实现代码、检查规范并进行 WSL GCC14 ARM64 交叉构建；不连接或
启动 Pi 测试，不以编译成功替代性能验收。

- `41eb80e`：InputSnapshotWork 按节点/子边准备，准备时保留旧快照；无变化复用原
  shared_ptr/version，临时节点逐项清理；同步入口驱动相同工作对象。
- `3d33831`：Paint 发布资源闭包使用本地命令和可信不可变子内容的 images/fonts，逐项
  合并有序集合，避免在每层组合中再次扫描子内容的全部展开命令。发现任何非可信
  子内容时回到实际展开命令收集，忽略其声明的资源集合。展开/数值校验没有删除。
- `10d4a84`：仅输入变化的 Build 也经过预算阶段；子边逐项比较，避免最后比较整棵
  nodes 或一个宽节点的整个 children 数组；根表面投影逐节点/边复制并过滤分离子树，
  删除旧递归 RemoveInputSubtree。完整输入快照和根表面投影准备好后才发布。
- `0886f0d`：增加外部伪造资源闭包及复制 PaintContent 的反例；已有可信嵌套资源测试
  继续覆盖字体/图片去重与排序。输入测试补无变化身份复用、取消、旧快照可见性和版本。

本轮未引入 Pi/主题/应用分支，没有改版本或保留旧实现兼容路径。

仍然需要诚实计量的边界：预留连续内存、单节点属性/gesture/string 复制、祖先链
查询和 SliderTrack、shared_ptr 最后一个引用的销毁都不是可抢占操作。根投影的祖先
判定仍随树深增长；不可将“每节点/边一个额度”宣称为固定微秒上界。Paint 展开/校验
依然访问展开后的内容，依赖收集优化没有解决所有累计 Paint CPU 开销。

Pi 开机后的统一验证固定为：

1. 重跑上一轮功能矩阵及新增输入/资源反例，特别覆盖 popup 分离/归还、tooltip、
   modal、无变化输入、候选取消、长子列表和输入命中一致性。
2. 两轮 scene_build_budget_probe，对比旧的 InputSnapshot 2.04–2.06ms 与 Paint
   约120ms；必须同时报告阶段累计、最大单步、总时间。仅降低单步不算整体提速。
3. 旧/新 scene_transaction_scaling_probe 对比 64/256/1024/4096 节点，区分准备、
   布局、全部校验/提交及回收；随后真实 Host 反馈和输入到呈现验证。
4. 若 Paint 累计仍高，单独拆分展开、数值验证、资源合并、工作对象分配；依据计时
   决定缓存复用，不为追求数字放宽校验。真实 GPU/输入验收仍为未完成状态。

证据目录 `/home/ss/build/prism/validation/host-input-paint-20261016`。

交叉构建结果：`0886f0d` 的 GCC14 完整构建通过，270 ELF，source_dirty=false；
代码规范通过（653 生产文件，最大 694 行）。本轮没有执行 ARM64 测试 ELF。

### 输入准备生命周期收口（2026-10-16，等待原生验证）

基线 `host-input-lifecycle-baseline-20261016` 指向 `8476c5e`。本轮不扩大架构重构范围，
补齐上一轮可恢复输入工作的失败和发布契约，以及宽节点数组增长问题。

- `d646da8`：InputSnapshotWork / RootInputSnapshotWork 在异常后进入不可恢复失败状态，
  不允许重新推进部分工作。准备时只计算候选版本，最终发布成功才更新 Scene 版本；
  在 Root 阶段之前取消不会消耗版本。推进时检查输入发布版本，过期工作不能覆盖更新
  的输入快照。这不是任意线程或任意 Scene 修改的并发协议，仍要求封闭候选或 owner
  同步调用；不能据此把借用 live Scene 的工作移到后台线程。
- `470f15b`：普通输入与根表面投影预留已知子边数量，避免逐边准备时因容量增长而
  反复复制之前的边。内存分配本身仍是同步调用，不宣称固定时间上界。
- 测试补临近发布时取消且版本不变、版本耗尽且旧快照保留、失败后禁止恢复、零/过期
  额度、投影期间已有更新发布以及 512 子节点下的完整几何/身份/版本一致性。

用户 Pi 仍关闭，本轮没有连接 Pi 或执行目标 ELF。新增测试只完成交叉编译；运行和
性能结论均待统一验证。上一轮输入/Paint 功能矩阵和两轮 CPU 对照计划继续有效。

当前可直接确认的生命周期缺口已补齐；尚未证明 Paint 全部展开/数值校验能够安全复用，
也未证明连续内存分配、祖先查询和最终共享载荷销毁是下一主瓶颈。这些应在 Pi 实测后
决定下一步，不继续以扩大重构来替代性能定位。既有物理 GPU/输入呈现验收仍未完成。

证据：`/home/ss/build/prism/validation/host-input-lifecycle-20261016`。

完整 GCC14 ARM64 构建 `470f15b` 通过，270 ELF，source_dirty=false；规范检查通过，
最大生产文件 694 行。这里只记录编译/静态检查，不记录测试运行或性能通过。

### 2026-10-19 Pi 统一复测：功能通过，累计 CPU 仍未收口

保留 `host-native-before-adjustment-20261019`（5d08561）基线。先测试上周冻结的
`470f15b`，再提交 `a2aad85`：可信子内容最后一个字体/图片依赖收集完成时直接推进
命令游标，省去额外的结束检查工作项。未放宽展开、数值及外部资源校验，没有平台、
应用或主题特例。此次小调整只消除冗余工作，没有证明稳定的总耗时收益。

完整 GCC14 ARM64 构建 270 ELF；原始冻结 dev 的 manifest/CMakeCache 保持不变。
调整前后各通过 74/74 原生项（71 功能项、3 probe），另各完成 8 项交错 CPU 对照。
固定旧 WM、外部 wlroots，对旧 Host、调整前 Host 各做两轮物理显示对照，调整后再做
两轮；旧/新应用各使用匹配的资源和业务 DSO，不混用重构前后的契约。
真实弹窗投影、接管、取消恢复、内容变化及静止回收通过。新 Host 六次常规物理会话
中的 V3D 全目标像素 oracle 每次均通过 103 cases / 104 readbacks（79 partial、14 full、
11 empty）。旧 Host、调整前后各完成两种 hover 场景，每种发送 120 次移动，共 720 次；
有内容变化场景各产生 18/19/18 次更新，无变化场景没有额外内容更新。

CPU 合成矩阵与真实界面必须分开解释：

- 最近 Build 基线与调整前的两轮交错对照：2049 节点输入快照最大单步约
  2.099→0.050ms，但阶段累计 2.098→3.761ms，Build 总时间 163.374→172.470ms，
  Paint 累计 120.199→126.854ms。可让出能力改善不等于总 CPU 改善。
- 调整前/后的另一组交错对照：2049 节点 Build 总时间 177.671→187.496ms，
  Paint 130.464→137.151ms，输入最大单步 0.065→0.170ms。结果有波动，不能将
  `a2aad85` 宣称为提速；4096 保留节点的校验/提交 CPU 中位数 200.101→190.974ms，
  同样不足以支持全路径改善。此处“提交”包含全部校验及准备，不是最终原子发布。

真实应用十轮 warm 交互，每项两次独立会话，单位为累计线程/进程 CPU 毫秒：

| 版本 | owner 线程 CPU | 应用进程 CPU | WM 进程 CPU | 零超时轮询 |
| --- | ---: | ---: | ---: | ---: |
| 重构前冻结 Host（874e9d9 生产代码） | 1201.9 / 1236.1 | 1635.8 / 1682.3 | 400 / 400 | 87 / 87 |
| 上周候选 470f15b | 1803.5 / 1796.8 | 2280.8 / 2262.8 | 400 / 400 | 3312 / 3312 |
| 本轮 a2aad85 | 1830.0 / 1858.4 | 2306.1 / 2335.3 | 410 / 400 | 3303 / 3300 |

物理对照跨越整套 Host 重构，不能把差额归因于上周单个提交。首次对照已表现为 owner
约 +48%、进程约 +37%；小调整后没有恢复。固定 WM 的 CPU 与根表面提交量相近，
当前证据将排查重点指向 Host。完成十轮交互的墙钟窗口约 4.9–5.0 秒，含动画和等待，
不应换算成渲染 FPS；WM CPU 来自粗粒度进程 tick。

工作额度诊断只修改私有测试 probe，保留生产 128 项、2ms 默认设置。只增加每轮工作
项上限，保持同一 2ms 软期限；用于区分调度开销和准备工作成本，不作为 Pi 默认参数。
512 项单样本零超时轮询降至 895，但 owner CPU 仍为 1796.7ms、进程 2262.6ms。
2048 项单样本进一步降至 300 次，owner CPU 1732.0ms、进程 2185.7ms。相对调整后
128 项两轮均值，轮询减少约 91%，owner CPU 只减少约 6%，仍比旧 Host 均值高约 42%。
两组仅各一轮诊断，不用于选默认值；轮询数量本身不能解释主要回退。两组功能及像素
校验也通过，全部 11 次物理会话 guard 恢复通过，最终无私有载荷进程遗留、前台为 tty1。

下一轮限定为可验证的两件事：拆分 Paint 的展开、数值验证、资源合并及工作对象分配，
同时在真实 Host 对齐这些阶段的累计 CPU/次数；再检查事务准备中不变内容的重复访问。
优先减少重复工作，只有证明可信摘要能在变换、裁剪、资源失效及外部内容反例下成立，
才复用校验结果。预算接口的“节点”已包含边/命令等细粒度工作项，需明确其语义并保留
跨阶段共享时间期限及输入公平性；不要直接提高默认上限作为性能修复。

全部运行位于私有 RAM / 受保护 VT，会话结束恢复原 VT 并回收测试进程；系统依赖
前后校验通过。供电边界记录为 0x50000（历史告警，当前位为零），沿用用户明确授权，
保留原始读数。没有替换正式桌面、系统库、原始构建或 Windows 备份。

**验收边界：**此次覆盖范围内未再出现 SIGILL，不能据此关闭全部历史问题。hover 的
发送迟到不是输入到呈现延迟；还未完成输入序列→处理→buffer→presentation 的端到端
关联，也未获得物理 input-to-photon 或逐帧 GPU 时间。功能及本轮像素回归通过，性能
验收未通过，不能宣布达到硬件瓶颈。

证据：`/home/ss/build/prism/validation/host-input-native-20261019`。`cpu-analysis.json`、
`adjustment/cpu-analysis.json`、`physical-analysis.json` 保留两组 CPU 与物理对照；
每轮保存完整 manifest、载荷归档、原始日志、guard 结果和捕获归档，诊断 probe 的源码、
编译配方及哈希也一并保留。最终构建 source fingerprint 为
`cf46397c755a0e0dd6d36ed07d71adf760fa1a5ed867ef76bcb40a39424319fd`。
后续文档提交不冒充已部署源码；再次部署需要生成对应完整构建记录。

### 2026-10-19 分层诊断：同步准备入口与 Paint 工作量

本轮冻结生产代码 `a2aad85`（文档 HEAD `9b5a016`），不修改生产算法、预算或接口。
在 WSL 用同一 GCC14 / -O2 配方编译独立诊断对象，链接私有测试程序；生产库、完整
270 ELF 构建、正式桌面和外部 wlroots 保持原样。测试固定 WM、当前应用资源及真实
Notepad 打开/取消十轮负载。以下是当前路径的成本定位，不把当前热点直接等同于相对
重构前版本的回退来源；后者仍需同路径旧/新对照或保留契约的消融实验。

#### 计时方法与有效性

先做 owner 线程嵌套 CPU 计时，区分 inclusive 与扣除已插桩子调用的 self。未插桩
子调用仍包含在 self 中；self 不是某一行代码的成本。Render worker 未开启这套计时，
应用进程 CPU 仍单列。所有细项仅统计 warm 十轮，未混入像素读回或冷启动。

逐次计时 Paint 的初版将 owner CPU 放大到约 6 秒，并使根 Build 次数从约60降至50，
已判定为明显扰动，**不使用其耗时及调用数量推算正常占比**。初步第二次 control 与
其他载荷准备时间可能重叠，也不作为性能基准；证据保留。后续补充：

- 粗阶段线程 CPU + 高频路径只计数，两轮 owner CPU 1943/1917ms，根 Build 均60。
- 高频路径约 1/256 伪随机抽样，仅测单调墙钟，避免逐项线程 CPU 时钟调用；新增载荷
  全部准备完成后串行 A/B/A/B。control 为 1788/1829ms，抽样版为1954/1990ms，
  根 Build 为60/60与60/61。诊断仍有扰动，细项只作量级与排序，不报告为无扰动性能。
- 后续进一步细分任务/反馈/弹窗入口，每层两轮；时间表给出实测范围或近似量级，
  不能将有嵌套关系的行相加。没有把插桩版当作优化版发布。

#### 确认的成本分布

十轮 warm 交互的线程 CPU（诊断版）：

| 路径 | 累计成本 | 解释 |
| --- | ---: | --- |
| Host 任务推进 | 约384–403ms | 主要成本下沉到文件任务启动及目录结果的界面回填，不是空转状态查询 |
| 文件任务启动 | 110–119ms / 10次 | 同步绑定、文字/几何准备及任务启动 |
| 文件面板结果回填 | 219–224ms / 10次 | `PublishFilePanel`，包含同步 UI 更新与布局；不是文件系统读取耗时 |
| 候选 BeginLayout | 126–143ms / 20次 | 重活在入口，后续分步 AdvanceLayout 累计仅约30ms |
| 候选绑定投影 | 149–162ms / 30次 | 包含值/目标校验、SetBinding 和 tooltip 树检查，尚未单独归因给某个容器 |
| 同步 ResolveLayout | 159–163ms / 100次 | 包含无变化快速返回及真正布局，不能把100次都算为重新布局 |
| Scene Build | 约574ms | 包含以下快照、Paint 等阶段；70次 Start 对应约60次 live Build + 10次候选 Build |
| Build 快照捕获 | 约126ms | 逐节点 CaptureSnapshotNode，并非 GPU 绘制 |
| DisplayListBuildWork | 约285–291ms | 不包含所有独立子树导出的 Paint 路径 |
| popup 准备 | 169–170ms / 29–30次 | 包含原生 child 的准备、复用检查与绘制内容处理 |
| Host Observe | 约39ms | 约1.47万次状态观察，但不是当前最大项 |
| 最终 CommitRegions | 约8ms / 10次 | 当前主要成本在准备阶段，不在最后一次发布 |

Paint 的低扰动路径统计约91–92万次发布推进、49万次展开推进、33万次校验推进。
其中缓存子视图命令引用复制约16万次、实例范围复制约35万次；校验遍历实例范围约32万次，
真正访问的普通命令约3500次、glyph约4700个。因此“已有缓存”没有消除组合时的范围
复制与工作推进，也不能把校验成本解释成重复验证全部字形。

抽样墙钟估计：Paint 发布推进约219–229ms，Expand 阶段约92ms，Validate约62–63ms，
Resources约2.8–2.9ms；这些包含调用/时钟开销、采样误差和可能的调度影响，且存在嵌套，
不与线程 CPU 表直接相加。资源集合微调不是下一轮主要方向；分配成本尚未独立测量，
不能将剩余时间统称为 malloc 或 GPU 等待。

#### 代码路径与实施边界

1. **先修同步准备入口的工作契约。** `PreparedRegionTransaction::BeginLayout` 在创建
   分步对象前已投影全部 bindings 并协调交互；`ProjectCandidateBindings` 先校验所有值，
   再经 `SetBinding` 重复校验/访问目标，最后检查 tooltip 树。把验证、绑定应用和全树
   预检纳入可恢复工作，入口只冻结输入和身份。进一步以“值身份 + 目标集合身份”形成
   差量；不能只比较值，新挂载的目标即使值没变也必须初始化。保留全输入验证与失败终态。
2. **任务/帧捕获统一使用可准备、可发布的路径。** 文件任务启动及回填当前直接写 live
   bindings，文字适配调用两次同步 `ResolveLayout`。改为私有候选准备，保留原可见状态，
   Ready 后一次发布；输入仍在对应 buffer 被采纳后开放。帧捕获的 `Scene::Build()` 仍
   同步循环 `AdvanceBuild(1024, max_deadline)`，内部可分步不等于 owner 线程已经让出。
   将帧准备接入 owner 预算及请求合并，以 UI、scene、configure、主题和资源身份拒绝
   过期结果。不可在 render worker 操作 live Scene。
3. **然后减少 Paint 重复工作。** PaintTraversal 固定 `Advance(1, deadline)`，父层即使
   有额度也无法批量推进；先按实际 CompletedWork 传递剩余额度，保留共享期限、取消和
   工作量上限，再验证收益。Prepared 子内容仍复制 Commands/Instances，后续可评估分段
   不可变视图与可组合验证摘要。不能直接删除外部内容、作用域、深度、数量和数值校验。

候选校验先 Build/展开/验证，提交后 live Scene 又标记 Layout/Paint dirty，且没有将候选
完整绘制结果直接发布，存在重复准备机会。但 Commit 还协调绑定、交互、动画、输入和
原生 child；只有发布状态与候选依赖完全一致，才允许复用候选结果，不能简单移动缓存。

实施按上述三类分别提交，完成后统一比较十轮总 CPU、最长 owner 调用、输入到呈现
关联及功能/像素一致性。应先验证单个改动减少了预期工作量，再判断总收益，不能将
“实现了分步接口”或“函数变短”当作性能收口。无需 Pi 专属默认值，也不引入旧接口兼容层。

证据：`/home/ss/build/prism/validation/host-phase-detail-20261019`。包含镜像源码、编译/链接
配方、基线哈希、逐轮 manifest、原始 trace、抽样计数、guard 及 `all-analysis.json`。
14 次受保护物理会话均通过，每次原生像素校验103 cases / 104 readbacks；最终恢复 tty1，
无私有测试进程遗留，系统依赖前后核验通过，供电记录为历史0x50000、当前位为零。
诊断仅针对本轮负载；GPU 命令执行、实际输入到呈现/光子延迟和内存分配归因仍未完成。

## 为什么补这轮验证

前两轮的真实Host诊断已经看到同步反馈约36ms，但单个固定负载不足以判断：

- 代价是随更新规模，还是随整个应用规模增长；
- 缩小Advance的节点batch是否能限制最长一次调用；
- 取消是否只是轻量标志变化，还是另一次同步长任务。

本轮probe调用真实Scene/PreparedRegionTransaction实现，不改内部算法。所有节点为
32×32 Box、重叠摆放于1024×768视口；没有文本glyph、图片、GPU或窗口呈现。
低密度节点3个属性，高密度节点7个属性及1个颜色binding。重叠并不代表典型应用布局，
选择它是为了固定局部更新、排除复杂文本/GPU/布局连锁的干扰，观察整树事务基准成本。

矩阵：保留节点64/256/1024/4096，替换内容1/32个叶节点，属性低/高密度，提交/取消，
每组合3次；最大规模另测batch8和128。每次Advance给1ms墙钟预算，通常batch32。
两次独立原生进程各102行，共204行；下表同组合6个样本取中位数。
每个样本重建source、先Build并AcknowledgeComposite，再测事务；重建source和最终
live Scene销毁不在事务阶段计时内，不能据此当作进程冷启动或总CPU基准。

计时使用线程CPU及单调墙钟，额外记录阶段内C++ new/delete次数与请求字节数。
计数不覆盖全部malloc或驱动内存，累计请求字节不是峰值RSS。100次空计时合计约
0.096ms CPU；分配计数本身也有观察开销，因此不把绝对时间当生产帧延迟。
本轮目的是规模关系、预算遗漏和生命周期归因，不是优化前后A/B提速验收。

## 实测：一个叶节点的替换随保留树规模增长

高密度、替换1叶、batch32，CPU中位数ms：

| 保留节点 | Advance累计 | 最后一步 | PrepareLayout | CommitRegions | 取消释放（独立取消样本） |
| --- | ---: | ---: | ---: | ---: | ---: |
| 64 | 0.324 | 0.057 | 0.097 | 1.578 | 0.096 |
| 256 | 1.302 | 0.249 | 0.390 | 8.199 | 0.437 |
| 1024 | 5.814 | 1.227 | 2.475 | 37.138 | 3.156 |
| 4096 | 25.135 | 5.675 | 11.963 | 157.226 | 14.334 |

冻结请求约0.02ms，没有随保留树显著增长。4096节点时，替换叶从1增到32：
Advance25.14→25.30ms，Commit157.23→158.60ms；相比之下保留树规模影响极大。
低密度4096节点替换1叶也需Advance18.03ms、Commit137.49ms，问题不只来自binding。

高密度4096节点、1叶替换：Advance **69709次new / 21.46MiB累计请求**；Commit
**291259次new / 46.89MiB累计请求 / 365024次delete**。取消候选则有69670次delete。
这些是阶段内分配/释放计数，不能等同于内存复制次数或认为每个delete释放同样大小。
Commit覆盖整个校验、索引、发布和同步回收，不能把157ms全部称为原子交换或纯校验。

### 调小batch无法修复最终整树步骤

4096保留节点、高密度、替换1叶：

| batch | Advance累计CPU ms | 最后一步CPU中位数 ms | 单步最大墙钟 ms | Commit CPU中位数 ms |
| --- | ---: | ---: | ---: | ---: |
| 8 | 26.022 | 5.728 | 5.750 | 157.143 |
| 32 | 25.135 | 5.675 | 5.795 | 157.226 |
| 128 | 24.937 | 6.124 | 6.173 | 156.925 |

1ms只是传给Advance的预算，不是实现已保证的上限。源码中复制循环结束后，一次性调用
PrepareInteractionTree；它不受节点batch切分。线程CPU与墙钟接近，不能把超时归咎于
单纯调度等待。PrepareLayout、Commit及取消析构也没有相应的工作切片。

## 基线源码确认的架构约束

### 1. 结果语义必须迁移到ModuleSession，不能只改SDK

ModuleSession::ShowFeedback在调用state.submit前把state.pending替换为新请求，提交失败
再恢复previous。同步时这个窗口不跨事件循环。若submit改为“入队即成功”，旧UI仍可见，
但业务层pending已经指向新请求，旧UI产生的合法action可能被拒绝。

因此需要分开 **visible request、pending request、终态结果**，不能沿用一个pending槽位
代表三件事。Host必须先交付提交结果，再交付同一请求的用户action；接收期间不重入业务
回调。Committed只表示新状态发布，不等于native呈现或输入接管，原adoption屏障和TTL
启动时机仍须保留。失败候选保留旧可见请求及其action路由。

### 2. 借用live树与共享可变memo不能直接交给worker

PreparedRegionTransaction的Pending保存const Node*、source_和弱生命周期标志，Advance
仍读取live节点。弱引用防止已销毁source继续使用，不会冻结跨步期间的全部可变输入。
TextShaper::Shape调用FT_Set_Char_Size，并复用Impl持有的FT_Face；当前绑定回调直接引用
ClientApplication::Impl。没有独立worker上下文，不能直接并发调用它。

RenderTree.paint_state是shared_ptr<PaintBuilderState>，用于owner侧可变memo。把RenderTree
换成shared_ptr<const RenderTree>并不能自动使其中的paint_state不可变。未来跨线程必须
分清已发布PaintContent与可变builder缓存；首版预算推进保持owner线程所有权。

### 3. 拓扑与快照身份要稳定

当前候选重新分配顺序NodeId，提交时又为新增节点分配live槽位；随后清空候选和live
render tree，并把整个Scene标记Layout/Paint/Composite。上一轮共享描述只减少部分深复制，
并未改变这条整树路径。缓存不能只按candidate index或单个revision复用。

## 选定设计

### A. 不可变generation与事务overlay

- SceneGeneration持有稳定NodeId对应的不可变节点记录、拓扑、绑定/区域索引及依赖身份。
  运行时交互会话、输入捕获和动画时间线按NodeId独立持有，不复制成第二套live会话。
- TransactionView引用基础generation，只持有新增/替换节点及真正改变的祖先记录。
  使用分块或持久化索引，让创建视图不复制整个槽位vector/map。只共享NodeDescriptor
  还不够；可变properties/layout在发布后也必须成为有身份的不可变值。
- 新NodeId在事务准备中保留身份，失败不回退generation计数，提交时不再重编号候选全树。
  旧输入快照持有旧身份；槽位复用仍依赖generation，不能弱化失效检查。
- Source、theme、viewport、资源epoch、绑定依赖等变更都有明确版本。输入hover不应简单
  地使整个长事务反复失效；保留节点交互状态在发布前投影或按实际视觉依赖更新。

### B. 请求与结果

当前开发契约直接改为：接收返回请求身份与Accepted/Rejected/Busy；结果包含同一请求身份、
所属UI generation及Committed/Failed/Cancelled/Superseded。Rejected不入队，Accepted
不承诺已显示，Committed仍要遵守native adoption。终态不得重复、错序或指向新owner。

每owner限制活动准备、待处理请求及结果积压。新请求是否替代旧pending必须由请求语义
明确规定，旧visible在新候选成功前保持。预留结果容量后才接收；不能用无限结果队列保存
大量superseded事件，也不能静默丢弃终态。上限属于通用框架配置，不按设备/应用写死。

迁移ClientApplication、AppHost、ModuleSession、C ABI字段/生产模块/fixtures/文档；
删除旧同步ShowOwnerFeedback语义，不提供一个内部调用Complete的兼容包装。
保留当前版本值以及必要的外部结构/参数合法性检查。

### C. 有预算的完整准备链与依赖传播

工作阶段为：冻结输入 → 局部结构校验 → 交互/索引增量 → 布局依赖传播 → 绘制内容准备与
校验 → 发布计划 → 最终guard → 发布 → 回收。

各阶段维护显式游标/工作队列，按节点/工作量及软时间预算让出owner线程。把一次整树
Layout或Validate包在一个任务里不满足要求；删除隐式Complete，未Ready的投影访问明确
拒绝。同步帮助函数不能绕过调度器偷偷完成剩余工作。

局部更新仅在依赖闭合时限于局部：尺寸变化可能向祖先及兄弟传播，主题或viewport变化
也可能合法影响整树。此时允许总工作量O(N)，但仍须分步执行；不能承诺所有更新都O(1)。
无关节点复用已发布的不可变结果，按真实依赖身份失效；保留原命令数、深度、资源和数值
校验，使用可组合的已验证摘要，而不是关闭验证。

首版在owner线程执行，复用现有整形服务但每次工作单元必须可控。若文本单元自身超过
预算，再引入持有独立font上下文的任务服务；它只接受不可变输入，回传带完整身份的结果，
不得从worker调用Scene、live input、可变paint memo或ClientApplication绑定回调。

### D. 发布和回收

发布前准备好索引差量、输入身份迁移和事件槽位，最终guard验证请求/UI及依赖身份；
发布阶段不做全树Build、整形、命令验证或批量分配。节点状态、输入身份和原生child意图
一起发布，之后才能交付业务结果。root clean与child接管屏障不可移除。

旧generation和取消候选交给受节点/字节上限控制的回收队列。仅移动shared_ptr后在同次
调用末尾递归析构不算异步回收；还需要避免最后一个引用释放触发整树级联销毁。
分块存储及显式拆解限定每个释放单元，队列过载时限制接收，关闭时排空且不调用已关闭owner。
首版按owner线程预算处理；只有证明对象纯CPU且没有线程归属后才移交后台回收。
预算是软时间目标和有限工作单元，不声称普通Linux提供硬实时上限。

## 实施提交边界与统一验收

建议下一轮集中完成以下提交，再统一验证，不为每个提交单独做一轮性能验收：

1. 请求/结果契约及visible/pending分离，同步迁移所有生产消费者与测试。
2. generation/overlay、稳定NodeId及增量索引，删除借用live节点的候选表示。
3. 可推进的依赖准备/校验和发布计划，移除Complete及提交中的整树重建。
4. 有上限的取消/回收与关闭路径，最后补齐交错、过载和资源失效用例。

验收同时覆盖：旧请求可见时新请求失败、旧action与新pending并存、新请求替代、取消、
关闭、resize/theme/image完成交错、源UI换代、NodeId复用、hover/动画期间推进、回调不可
重入、终态唯一、队列高水位和回收排空。资源/像素测试继续保持原判定。

复跑本轮规模矩阵，重点看局部独立更新的分配/CPU是否还随无关保留节点数增长，准备的
最后一步及取消是否仍出现整树尖峰；加入有真实布局依赖传播的场景，不能靠本轮独立Box
负载作弊。之后统一做真实Host A/B、多事务输入、native像素/child恢复和GPU提交关联。
所有线程CPU与内存积压都要统计，不能只把耗时移到worker就宣称整体优化完成。

## 本轮验证与证据

- 完整GCC14 ARM64构建268 ELF，原267 ELF哈希全部与874e9d9生产基线相同。
- Pi四项相关原生回归通过：scene_region_transaction、scene_state、scene_gesture、
  client_feedback；两次scaling probe通过，共6个bounded原生执行，204行数据。
- 每个目标执行限60秒，私有RAM载荷及系统库前后核验、进程组回收通过；四个供电边界
  读数均0。没有启动物理compositor、重做GPU像素回归或测量鼠标端到端延迟。
- 代码风格、diff检查通过；本轮构建和目标执行无失败。没有替换正式桌面或系统库。

probe源码：`tests/probes/scene_transaction_scaling.cpp`，只在tests构建，不安装，也不把
平台相关时间阈值作为CTest硬性通过门槛。它使用Linux/POSIX计时与分配统计，只是Pi验证
工具，不向生产引入平台特例。

证据：`/home/ss/build/prism/validation/host-transaction-scaling-20261016`，包括完整清单、
BUILD_CHECK/FINAL_CHECK、analysis、两次原始JSON、载荷/捕获归档、run.py及全部日志。
manifest SHA256：`d975b172c54edf15ef6fc7a69225f6e4be280ae7b05766c51e9521771d7a4012`。
WSL可用约896GiB，当前dev及受保护证据保留，未删历史副本；Pi此次使用小型私有载荷，
没有清理更多目录。生产架构重构尚未实施，本文明确记录验证结论与选定迁移路线。

### 2026-10-19 准备入口与 Paint 预算实施

本轮基线标签 `host-preparation-before-20261019` 指向 `b5aa5c0`；其生产代码对应上一轮
已验证的 `a2aad85`。实施按职责分别提交：

- `787baa9`：候选绑定的模型约束、目标检查、应用与 tooltip 全局检查成为可恢复工作；
  `BeginLayout` 冻结输入后返回，交互协调、状态样式和布局准备在 Advance 内推进。
  发布前保留节点的状态捕获也改为按槽、节点、子边推进，删除旧递归 `CollectMountPairs`。
  仍验证全部输入并初始化新增绑定目标；不以“值未变”跳过新目标，不保留旧接口。
- `daba68b`：文件面板回填保留来源文本未变化时的已换行投影，随后仍按当前布局验证和
  重新换行。避免先写回原始长文本、再写入同一换行结果而制造两次布局失效。
  这属于共享文件任务提供者的文本契约，不依赖应用名称、主题或 Pi 平台。
- `67645ce`：PaintTraversal 将剩余额度传给 PaintPublicationWork，并按实际完成量
  扣减；不再把父层批量拆为大量 `Advance(1)` 往返。共享 deadline、工作项上限与
  默认 owner 额度均保留。此项没有消除 PreparedView 的命令引用和实例范围复制。
- `52d1704`、`7a1caf5`：迁移所有权测试对旧私有收集入口和旧阶段集合的引用，保留
  只读不复制、发布写入隔离、零额度、到期不推进、取消及失效检查。

新增测试覆盖输入冻结、新挂载目标、无效绑定失败隔离；相同长文本回填不增加 Scene/
Pixels revision，resize 后重新适配；Paint 批量 1/2/7/128/1024 的输出及累计工作量
一致。全量构建首次发现两处测试仍调用已删除的私有函数，首轮 Pi 回归另发现旧阶段
数量断言；均保存失败日志并迁移断言，没有为测试恢复过时生产接口。

#### 本轮尚未完成的架构范围

上述三项提交**不等于上一节 P1/P2/P3 全部完成**。候选绑定尚无独立的目标集合身份
差量缓存，输入冻结仍复制 BindingValues。文件任务启动/回填仍同步修改 live Scene，
`UpdateOwnerFilePanelText`/`UpdateOwnerConfirmationText` 仍使用同步布局，
`CaptureFramePacket` 仍同步 Build。文本投影修正只消除一种确定的无效重复工作。

代码核对确认两个约束需要连同接口一起迁移：

1. `Scene::BeginOwnerModal` 要求布局已解析；TaskIdentity、模态 token、presentation
   generation 与提交后输入门闩不能简单延后其中一个。下一步需让任务先处于 Preparing，
   由私有候选完成绑定、文本和控制几何检查；成功后发布候选及模态身份，随后仅在对应
   FramePacket 被提交采纳时开放输入。取消、回填合并、resize、UI 替换及准备失败都
   必须有明确结果，准备失败不修改原可见 Scene。
2. 当前 `Scene::AdvanceBuild` 的 Apply/InputGeometry/Publish 阶段会写 live 几何、
   输入缓存和 RenderTree；`CapturePopupFrame` 还可能撤销 child adoption，触发第二次
   根 Build。不能仅把同步 while 换成跨 Pump 的 Advance 调用。应先让准备结果拥有
   几何、绘制内容和输入快照，以 UI/scene/pixels/configure/theme/resource 身份校验，
   再一次发布；过期或 root fallback 重新准备，输入采纳仍对应实际提交结果。

下一阶段优先解决上述准备/发布契约；没有证据支持以增加轮询额度或平台特例代替它。
CPU 优化、最长单步预算与端到端输入延迟分别验收，不能互相冒充。

#### 统一验证结果

WSL GCC14 完整构建 `7a1caf5`、270 ELF 与规范检查通过。首轮73/74，迁移测试阶段断言
后补跑通过；完整清单确认仅 `scene_node_ownership_test` ELF 改变，其余269个与首轮
完全相同，最终74项覆盖通过。另完成旧/新交错 CPU probe 8项及固定 WM 的四次物理
会话；两次新版本会话各103案例/104读回像素检查通过，四次均恢复 tty1 并回收专属会话。

十轮真实任务交互，顺序为旧/新/旧/新，每次完成全部载荷准备后串行测量：

| 项目 | `a2aad85` 两轮 | 本轮两轮 | 均值变化 |
| --- | ---: | ---: | ---: |
| owner线程 CPU | 1795.92 / 1816.75ms | 1709.18 / 1759.45ms | −3.99% |
| 应用进程 CPU | 2271.78 / 2289.37ms | 2183.69 / 2247.35ms | −2.85% |
| WM进程 CPU | 380 / 400ms | 400 / 420ms | +5.13% |
| 根 Build 次数 | 59 / 61 | 60 / 61 | 接近 |
| 根布局次数 | 60 / 60 | 50 / 50 | −16.67% |
| owner poll 次数 | 3684 / 3701 | 4723 / 4726 | +27.95% |

每轮 child 提交20次，输出 buffer 提交旧170/174、新173/173；不能把少画大量帧解释成
CPU收益。只有两次样本/版本，WM数值亦有波动，不宣称统计稳定的大幅提升。整体交互
墙钟均值仅约−1.0%；该工作负载包含动画与等待，不将它换算为鼠标输入延迟或峰值帧率。

合成 CPU 规模实验：4096个保留节点、替换1叶、rich、batch32，两轮共6样本的
**验证加提交 fixture** CPU 中位数188.94→134.09ms（约−29.0%）；它包含 BeginValidation、
循环 AdvanceValidation 和 CommitRegions，不能称作最终交换步骤本身耗时。
候选布局 fixture 为18.86→20.27ms，反而略增。Build单项预算1的2049节点总墙钟
171.47→166.46ms，Paint累计126.03→121.24ms；此probe没有提供批量预算，不能用它
单独证明预算转交的收益。以上均不是GPU或端到端输入测试。

结论：本批有小幅真实 Host CPU 收益和明确的重复布局减少，但新增分段推进同时提高了
轮询次数，软件成本远未收口。下一步优先处理前述任务候选与帧准备发布契约，并核对
Ready结果复用，避免候选验证后再次对同一内容同步Build。不要直接提高默认节点额度，
也不要宣称已达到硬件瓶颈。PreparedView组合复制、同步popup准备、真实输入到呈现
关联及逐帧GPU计时仍保留为后续项目。

证据 `/home/ss/build/prism/validation/host-preparation-implementation-20261019`，含
初轮失败、测试迁移、完整清单、载荷归档、CPU分析、四次会话及像素原始记录。
性能载荷生产来源为 `52d1704`，测试迁移后 `7a1caf5` 只有该测试ELF改变；最终完整
fingerprint为 `1c4151d44d83` 前缀，性能/首轮载荷为 `83a954df67e3` 前缀。
用户单独授权后，仅清理Pi旧 `wm-effects-preblur-7e474934531a-20261019T014133Z`
的share/tests副本，释放264515584字节；日志、manifest、最新基线及WSL归档保留。
正式桌面与外部wlroots未替换；供电仍为历史0x50000/current=0，不清零历史未覆盖事项。

### 2026-10-19 任务私有准备的绑定事务基础

基线标签 `host-binding-candidate-before-20261019` 指向 `152d70f`。本轮完成任务候选的
底层前置契约，尚未完成上一节的 Host 任务入口及帧准备/发布迁移：

- `84b2194`：增加 `Scene::PrepareBindings`，不替换区域拓扑，保留 NodeId；共用现有
  候选准备、布局、发布验证和提交实现，避免再建一条同步绑定发布路径。
- `7dc947d`：删除没有生产调用方的 `Scene::Preflight`。测试同步驱动迁入
  `tests/support/region_transactions.hpp`，原调用方一起迁移，没有保留兼容入口。
- `d789a71`：新增候选用例使用 typed Blueprint 构造；覆盖逐项推进期间 owner 不变、
  旧输入快照隔离、提交后身份保留、取消、准备失败和过期候选拒绝。

GCC14 ARM64 全量构建通过，270 ELF，冻结提交 `d789a71`，完整 fingerprint
`03b3039f0d43d8b8e840c0c345338f7d3483881993c3adb197498d84f8c7f3db`。
代码规范检查通过。两次中途构建为代码审查调整主动停止，未用于目标验收，日志保留。
Pi 私有 RAM 载荷21/21相关原生回归通过；前后52文件/49560212字节校验与系统依赖
校验通过，所有测试进程组退出。最终tty1，供电历史0x50000、当前标志0，沿用用户有限
RAM测试授权。本轮未清理Pi历史载荷，未替换正式桌面或系统依赖。

此轮没有新的FPS、GPU或物理输入延迟测量，也不能宣称任务同步工作已经消除。
`BeginOwnerFileTask`/`BeginOwnerConfirmation`及回填仍修改live Scene；候选提交仍会
使Layout失效，帧Build仍同步。下一步实施必须一起处理以下边界：

1. 任务先保留TaskIdentity并进入Preparing；绑定、文字适配与几何检查在私有候选推进。
   取消清理须覆盖尚无OwnerTaskScope的阶段；UI替换、resize及回填合并须使过期候选
   失效或重新准备，失败不得修改当前可见Scene。
2. 发布前验证身份，复用已准备布局，避免提交后再对同一内容同步ResolveLayout。
   模态token和presentation随成功结果建立；输入只在对应提交画面被采纳后开放。
3. 帧准备结果还需独立拥有几何、绘制和输入快照，再推进跨Pump Build及popup回退。
   仅把现有同步循环挪到Pump中不能保证live状态隔离。

证据：`/home/ss/build/prism/validation/host-binding-candidate-20261019`。本节为验收后
Markdown记录；后续部署需重新构建完整源码身份。上述剩余事项仍为软件架构工作，
没有证据表明已达到硬件瓶颈。

### 2026-10-19 Host 任务入口接入私有 Preparing

基线 `host-task-preparing-before-20261019` 指向 `be6b31d`。本轮已将确认框和文件面板的
启动、回填及布局变化接入跨 Pump 候选推进，不再只提供未使用的底层接口：

- `52a9c26`：候选发布复用已经验证的完整几何，消费旧 Layout 失效；之后交互/状态协调
  若引入新几何变化，仍保留新的 Layout 失效。输入几何与快照另行失效，不能把旧输入
  当作新几何。新增断言验证提交后 Build 不重复布局。
- `90a0fe7`：提供者先保留 TaskIdentity、进入 Preparing，再由共享 owner 工作预算推进
  构造、初次布局、文字适配、最终布局和发布验证。成功后建立/刷新模态和 presentation，
  输入仍以对应提交画面的采纳为准。删除旧同步文字准备函数及仅服务旧调用栈的 generation。
  连续文件回填合并到最新候选，相同 view 不重新准备；取消也清理尚无 scope 的任务。
- `5b4ad7b`：待发布绑定由 PendingOwnerTask 私有持有，成功提交后才替换共享绑定。
  其他区域安装/反馈准备只能读取已提交投影，不能提前发布尚未准备完成的任务字段。
- `6ecf299`：父 configure 仅序号改变、布局未失效时不重启任务候选，保留原生窗口身份，
  仍按当前 configure 更新呈现绑定与采纳屏障。

测试迁移提交 `95b8a8f`、`d70e4f4`、`1fa67cf` 及 `6ecf299` 的测试部分：不保留生产同步
驱动；夹具显式推进 Preparing。接受请求后的布局失败交付一次 Failed 终态，重新准备
期间保持 Preparing，模态输入 epoch 可更新而原生 surface lifetime 保留。确认框新请求
的滚动重置在候选中进行，发布捕获不会用旧 live offset 覆盖显式候选滚动。

#### 统一原生回归

GCC14 ARM64 全量270 ELF、代码规范及 diff 检查通过。最终冻结提交 `6ecf299`，fingerprint
`d8be8359d6b7a2691c75a6469c1916e5136db5c018861a94dbf239e609b9515f`。
最终同一载荷 **33/33** Pi 原生回归通过，覆盖任务生命周期、确认框、文件面板、反馈、
模态动画/绘制/呈现、Host准备与重叠、Scene候选/所有权/状态/输入/tooltip等。
测试明确覆盖单工作项推进时live Scene不变、尚未建立scope时取消、连续回填合并、
共享绑定隔离、准备期间旧帧回执不能开放输入、布局复用，以及native dialog旧epoch拒绝。

首轮27/33，第二轮32/33；失败断言涉及旧同步准备、旧token/epoch及夹具推进假设。
另经代码审查修复待发布绑定泄漏和无变化configure的多余准备。保留全部失败日志、
未部署的中间构建和一次主动停止构建记录；未为测试恢复同步兼容入口。

最终64文件/146159436字节前后哈希与系统依赖核验通过，测试进程组全部退出。
Pi仍在tty1，历史供电0x50000、当前标志0，沿用用户有限RAM测试授权。
分别取得用户授权并核验归档/日志/文件/进程后，仅删除本轮 `9d33a3801c92-20261019T081124Z`
和 `9a25f770cd1f-20261019T082104Z` 两份私有载荷的share/tests，均释放146477056字节；
日志、manifest及WSL归档保留。当前载荷不清理。原冻结dev manifest/CMakeCache哈希未变，
未替换正式桌面、外部wlroots或系统库。

#### 主架构剩余范围

本轮不是帧 Build 异步化完成，也没有新的物理显示、GPU或输入到呈现延迟性能结论。
原生测试中的受控提交回执不能冒充真实Wayland/KMS呈现。下一步主线是帧准备结果隔离：
让结果独立拥有几何、绘制和输入快照，统一root/child/fallback的身份校验与原子发布，
再把CaptureFramePacket的同步Build迁出调用栈。generic BeginOwnerTask/RefreshOwnerTask
仍服务已挂载区域；本轮异步接入范围是共享确认框/文件提供者。

文字适配仍按段同步执行，候选入口复制、发布协调/收尾也未全部变为固定成本单步。
每次任务候选仍需要场景级验证，未证明累计CPU下降；持续输入/动画引发的重准备成本
需要后续真实负载验证。继续以可实现的预算、总CPU、呈现和输入延迟分别验收，不能据
功能通过宣布硬件瓶颈已到。

证据：`/home/ss/build/prism/validation/host-task-preparing-20261019`；最终结果位于
`geometry-final/captured/native/units-result.json`。本节是验收后的Markdown记录，后续
部署需重新生成完整构建身份。

### 2026-10-19 帧 Build 发布边界验证与实施约束

基线 `host-frame-publication-before-20261019` 指向 `3304eee`。本轮先验证跨 Pump 所需的
隔离契约，没有修改生产代码或把现有 Build 循环直接接入 Pump。
`95102a2` 增加独立 `scene_build_publication_probe`，`f420e0a` 修正探针夹具：根节点尺寸
由 viewport 决定，必须用显式宽度的子节点检查几何变化。首轮记录保留，不用于几何结论。

Pi 最终观察结果：

| 注入场景 | 实际结果 |
| --- | --- |
| 已发布子节点宽度100，准备宽度200，停在RenderStart | generation未变，但live宽度已为200，输入快照已替换 |
| 此时销毁BuildPreparation | live宽度仍为200，没有恢复为100 |
| 捕获宽度200后、LayoutStart前再请求宽度300 | 修改被接受；最终宽度仍为200，Layout失效被清除 |

这是对**私有、当前要求同步或封闭候选执行的接口**主动插入交错操作，证明不能直接跨
Pump使用；不是现有生产路径已经发生同样竞态的证据，也不是提交回执已提前采纳输入
的证据。只在末尾增加revision检查，无法撤销此前的live几何、hover或输入快照写入。

代码审查明确了必须共同迁移的边界：`scene_build.cpp`的Apply写布局/轮廓，Floating
可能关闭popup/tooltip，InputGeometry更新交互状态，Text准备编辑控件视觉，InputSnapshot
写Scene快照缓存。`CaptureFramePacket`还有原生导出失败后的第二次同步Build；
`HandleFrameOpportunity`则在当前调用结束时立即回复permit。单独改其中一个循环不闭合。

#### 后续实施顺序与验收条件

1. 建立只包含帧数据的输入投影和准备结果：冻结内容及视觉交互值，私有持有布局、轮廓、
   文字视觉、RenderTree、根/子绘制及输入快照。将上述准备阶段改为读取投影、写结果；
   popup/tooltip可用性变化形成待校验的发布决策。取消和失败不得修改owner派生状态。
   不整体复制再替换Scene：`Node::Project`刻意不复制完整编辑历史和控件会话；手势和
   模态事件队列可被消费，不能随帧结果覆盖或重新投递。实时输入会话仍归owner管理。
2. 建立统一发布入口：核对UI、worker、configure、主题、资源、模型及popup/modal/输入
   几何身份；只安装匹配的派生结果，不消费准备期间的新失效。原生导出失败先完成根
   fallback，根输入排除范围与子表面身份必须属于同一结果。输入开放仍由对应提交回执
   决定。旧RenderTree和共享缓存的生命期要覆盖准备与取消，不保留悬空previous指针。
3. 最后接入Client跨Pump推进：保留FrameOpportunity，完成或取消后恰好结算一次；删除
   CaptureFramePacket同步Build及第二次fallback Build。覆盖UI替换、resize、资源更新、
   每阶段取消、旧提交回执、连续输入/动画和原生弹窗回退。持续变化下记录重准备次数，
   避免通过无限丢弃候选换取单次Pump变短。

这三项属于同一个发布契约，实施可以分commit，功能与物理性能统一验收。发布协调本身
仍需测量最大耗时；不能把无回调的owner串行提交等同于固定成本。性能门槛同时观察
owner总CPU、最长占用、分配/峰值内存、重准备次数和输入到呈现延迟。

#### 本轮验证范围

GCC14 ARM64完整构建271 ELF、规范检查通过；冻结提交 `f420e0a`，fingerprint
`6ef82a3d8b499ce7f4b60ac27348d27f3b57e955b1252a3046e578d15a395a29`。
与上轮冻结构建比较，原有270 ELF全部字节不变，仅新增探针。最终两个Pi探针运行成功，
其中发布探针输出的是上述隔离缺口，不能将退出码0称为隔离功能通过。

现有单工作项计时探针在65/513/2049节点下总墙钟约5.14/41.14/168.06ms；Paint阶段
分别推进7945/63049/251977项，占记录阶段时间主体。此探针使用合成shaper，逐项读钟，
有明显观测与推进开销；这些值不是实际Host帧耗时、Skia字体成本或GPU瓶颈证明。
它提示后续仍需区分单次让出与累计工作量，不给出本轮性能收益结论。

两轮私有载荷各2760184字节，无需清理Pi旧载荷；前后文件/系统依赖哈希通过，测试
进程组全部退出，供电历史0x50000、当前位0。未启动物理桌面会话，没有新GPU、FPS或
输入到呈现验收。本轮未实施结果隔离，不能据此宣布帧Build异步化或框架重构完成。
证据：`/home/ss/build/prism/validation/host-frame-publication-20261019`，最终结果在
`child-final/captured/native`，旧270 ELF比对在`elf-comparison.json`。
