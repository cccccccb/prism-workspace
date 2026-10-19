# WSL2 ARM64 development and recovery

## 产物维护

每个新开发步骤开始前，按[WSL 产物清理规则](WSL_ARTIFACT_CLEANUP.md)回收旧展开构建、
打包和验证副本，保留当前完整构建、SDK、最新验收及历史原始证据。先验证可恢复归档，
再删重复或已归档的展开产物；维护不触及 Pi 和 Windows 备份。

## 2026-10-19：Host 准备预算与 Paint 批量推进验证

基线 `host-preparation-before-20261019`（b5aa5c0）保留。787baa9 纳入候选绑定与发布前
捕获预算，daba68b 保留未变化的文件面板文本投影，67645ce 转交 Paint 剩余工作额度。
52d1704/7a1caf5 迁移测试私有入口及阶段断言；不恢复旧接口。GCC14 完整270 ELF、
规范检查通过。首轮73/74，唯一测试断言迁移后补跑通过，其余269 ELF字节不变；
最终74项覆盖、交错CPU probe 8项、四次物理会话和两轮103案例/104读回通过。

同一WM下十轮交互 owner CPU均值1806.34→1734.32ms（−3.99%），应用进程−2.85%；
根布局60→50次，但poll约3693→4725次，WM CPU没有改善。收益有限，不宣称达到硬件
瓶颈。任务私有候选及跨轮帧发布尚未完成：live几何写回、模态建立和提交后输入采纳
需要一起迁移；当前同步Build/ResolveLayout仍在，不能把这批提交称为P1/P2/P3全部收口。

详见[实施与结果](HOST_TRANSACTION_ARCHITECTURE.md#2026-10-19-准备入口与-paint-预算实施)。
证据 `/home/ss/build/prism/validation/host-preparation-implementation-20261019`；最终构建
7a1caf5，性能载荷生产ELF与52d1704相同。四次恢复tty1，系统依赖校验通过，正式桌面
未替换。仅按单独授权清理一份已核验归档的Pi旧载荷share/tests，日志和最新基线保留。

## 2026-10-19：Host 分层诊断完成，生产代码未改

固定 `a2aad85` 的当前 Host / 外部 wlroots / WM，在独立测试程序中分层计时、计数及
低频抽样，完成14次受保护物理会话；每次103案例/104读回像素检查及会话恢复通过。
逐项线程CPU计时明显扰动高频 Paint 路径，已排除；无插桩对照 owner CPU 为1788/1829ms，
计数及抽样仍有约百毫秒级扰动，细项用于归因而不是宣称性能提升。

定位到任务启动/结果回填、同步布局准备及绑定投影、快照捕获、Paint 组合重复访问。
Paint 资源收集合并只有几毫秒量级；只改此处或轮询策略不能解决主体成本。生产仍有
同步 Scene::Build/ResolveLayout 入口，分步内部接口不代表 owner 已经让出。
下一步先处理同步准备和绑定差量，再处理任务/帧发布，随后减少 Paint 重复推进。
详见[分层诊断](HOST_TRANSACTION_ARCHITECTURE.md#2026-10-19-分层诊断同步准备入口与-paint-工作量)。
证据 `/home/ss/build/prism/validation/host-phase-detail-20261019`，含全部有效与排除样本。
最终 tty1、测试进程清空，供电历史0x50000/current=0；生产构建和默认额度未改。
本轮不清零输入到呈现关联、分配归因及逐帧GPU计时待办。

## 2026-10-19：上周待测输入/Paint 候选完成 Pi 复测

保留基线 `host-native-before-adjustment-20261019`（5d08561），`a2aad85` 消除可信子
资源闭包最后一项之后的冗余推进。GCC14 全量 270 ELF、规范检查通过；调整前后各
74/74 原生回归与各 8 项交错 CPU probe 通过。固定旧 WM/外部 wlroots，完成 11 次
受保护物理会话（含两次工作额度诊断），像素 oracle、真实弹窗恢复与内容/hover 场景
通过。最终 tty1 恢复、私有测试进程清空、系统依赖校验通过，供电为历史 0x50000、
当前告警位为零；正式桌面、系统库及原冻结 dev 未替换。

**功能通过不等于性能通过。** 输入快照长单步明显缩短，但 Paint 累计成本未收口。
十轮真实交互 owner CPU 从旧 Host 的 1.20–1.24s 增到候选 1.80–1.86s，WM CPU
基本不变。仅诊断性增加工作项额度使轮询下降，却未消除主要回退；生产默认值未改。
下一步对齐真实 Host 的 Paint 展开/校验/资源合并/分配及事务重复处理。物理鼠标
输入到呈现关联与逐帧 GPU 计时仍待完成，不宣布达到硬件瓶颈或清零全部历史问题。

详见[事务架构复测记录](HOST_TRANSACTION_ARCHITECTURE.md#2026-10-19-pi-统一复测功能通过累计-cpu-仍未收口)。
证据 `/home/ss/build/prism/validation/host-input-native-20261019`；完整构建 fingerprint
`cf46397c755a0e0dd6d36ed07d71adf760fa1a5ed867ef76bcb40a39424319fd`。
以下“等待 Pi”段落保留为历史实施记录，其本轮覆盖项目已按上述范围完成验证。

## 2026-10-16：输入工作生命周期补齐，仍等待 Pi

基线 `host-input-lifecycle-baseline-20261016`（8476c5e）。`d646da8` 补输入准备失败终态、
发布时更新版本及过期发布检查；`470f15b` 预留子边容量并增加宽节点/取消/失败用例。
GCC14 完整 ARM64 构建通过（270 ELF），规范检查通过。用户 Pi 仍关机，本轮没有
连接目标或运行测试 ELF；与上一轮待测候选一起统一验证，不宣布性能收益。
证据 `/home/ss/build/prism/validation/host-input-lifecycle-20261016`。

## 2026-10-16：输入快照与 Paint 依赖准备，等待 Pi 开机

基线 `host-input-paint-baseline-20261016`（a6afab3）保留。`41eb80e`、`10d4a84` 将输入
节点、子边比较和 popup 根表面投影接入预算工作，同步入口复用该实现；`3d33831`
复用可信子 PaintContent 的资源闭包，外部内容仍扫描实际展开命令；`0886f0d` 补反例。
WSL GCC14 完整构建通过（270 ELF），代码规范通过。**用户已关闭 Pi，本轮未连接 Pi、
未执行原生测试，不声明性能收益。** 后续先统一功能回归，再做两轮 Build/事务 CPU
对照及真实 Host 输入呈现验证。证据 `/home/ss/build/prism/validation/host-input-paint-20261016`，
细节见[事务架构记录](HOST_TRANSACTION_ARCHITECTURE.md)。

## 2026-10-16：Build 主链统一原生验证

保留 `0064ba3` 基线；`5e52017`、`2ef897f` 完成可恢复 Paint 发布与 Scene/RenderTree/Painter
主链接入，`c326475`、`15f2eef` 修正实际回归暴露的测试契约。GCC14 全量 270 ELF，
Pi 最终 71 功能项 + 3 probe 全通过；首轮失败记录保留。六次最终边界供电均 0x0。
两轮 2049 节点 Build 的 InputSnapshot 单步约 2.04–2.06ms，Paint 累计约 120ms。
4096 保留节点对冻结版本的校验/提交 CPU 中位数约153→181ms，累计成本未改善，
不能宣布性能验收通过或达到硬件瓶颈。下一步限定输入快照与 Paint 累计成本；本轮
未运行物理呈现/真实输入延迟验证，既有 GPU/native 待办不清零。正式桌面与原冻结 dev
未替换。详见[主链收尾](HOST_TRANSACTION_ARCHITECTURE.md#build-主链统一验证与收口判定2026-10-16)，
证据 `/home/ss/build/prism/validation/host-build-closure-20261016`。

## 2026-10-16：Host事务规模实验与架构决策

保留1846121基线，9c50237只新增CPU原生probe，完整268 ELF中原267 ELF字节不变。
Pi四项相关回归及两次102行规模实验通过。固定替换1叶，高密度保留节点64→4096时提交
CPU中位数1.58→157.23ms；1ms准备预算的最后一步约5.7ms，batch8/32/128均未解决，
取消释放约14.3ms。确认整树事务/最终步骤预算遗漏/同步释放；不把无GPU合成实验当作
真实帧或输入延迟。确定不可变generation、增量依赖准备、明确请求结果和预算回收路线，
生产架构尚未改写。见[事务架构决策](HOST_TRANSACTION_ARCHITECTURE.md)，证据在
`/home/ss/build/prism/validation/host-transaction-scaling-20261016`。四供电读数0，正式桌面未变。

## 2026-10-16：Host不可变节点描述共享

保存5960d72基线，1be655d/874e9d9分别共享构造期描述和已解析状态规则；gesture、theme
refs及交互/布局保持独立。完整267 ELF、WM字节不变；Pi相关69/69、9物理会话、两轮
103场景/104读回、480 motion及134315条trace零丢失。生产进程CPU−0.83%、UI−0.44%，
区间重叠且新root略少，未建立明显整体收益；同步反馈仍36.22ms（有观察器）。最终汇总
首次因硬编码18次hover更新失败，按原probe定时更新契约修正并保留失败证据；旧19、新18。
用户批准后仅清理两份已归档Pi旧载荷的bin/share/tests，释放约667MiB，日志/最新基线保留。
见[节点描述共享](HOST_NODE_DESCRIPTORS.md)，证据在
`/home/ss/build/prism/validation/host-node-descriptors-20261016`。下一步应完整迁移事务
接收/提交与预算准备/回收，尚未达到硬件瓶颈；正式桌面未替换。

## 2026-10-16：Host候选布局与快照复用

保留46d6036基线，b9f8db0/39dedfe分别消除Snapshot临时节点构造和候选校验的无条件
重复布局，补图片/滚动/popup元数据同步失效及测试。完整267 ELF、WM字节不变；
Pi相关69/69、9物理会话、两轮103场景/104读回、480 motion、134699条trace零丢失。
生产UI CPU−4.43%、进程CPU−2.57%，十次反馈Layout30→20次；诊断克隆61.57ms、
校验95.68ms、同步回收41.36ms仍待架构优化，尚未实施异步事务/预算回收/描述共享。
24个边界供电读数current flags全部0。见[候选布局复用](HOST_LAYOUT_REUSE.md)，证据在
`/home/ss/build/prism/validation/host-layout-reuse-20261016`；正式桌面未替换。

## 2026-10-16：Host区域事务阶段细化

保留324882b基线，fd0cf9f移除已冻结替换Blueprint的第二次递归复制。完整267 ELF、
WM字节不变；Pi相关69/69、9物理会话、两轮103场景/104读回及480 motion通过。
生产进程CPU+0.34%、UI+0.52%，未建立净收益。134694条分段trace零丢失，观察开销
约14%；十次反馈冻结Blueprint仅0.60ms，保留节点克隆6130次/67.86ms、候选校验
119.10ms、同步回收45.07ms。Snapshot初始化53.19ms、填充177.81ms。下一步明确
pending/commit契约、有界准备/回收和不可变节点共享，禁止直接将借用live Scene的
准备移交任意线程。见 [事务阶段细化](HOST_TRANSACTION_PHASES.md)，证据目录
`/home/ss/build/prism/validation/host-transaction-phases-20261016`。正式桌面未替换。

## 2026-10-16：Host不可变内容与快照复制优化

保留669d544基线，5658246/350cf7b/97e2a66分别提交不可变展开/验证复用、快照转移与
已解析dialog布局共享、图片依赖集合复用。GCC14完整267 ELF、WM字节不变；Pi相关
69/69、9物理会话、两轮原生103场景/104读回及480 motion通过。生产A/B/A/B进程
CPU−6.99%、UI−7.38%，峰值RSS+0.53MiB；root旧56/52、新55/55次。细化展开CPU
226.57→56.89ms，Snapshot仍231.96ms；ShowFeedback最长54.60ms同步CPU长事务。
尚未到优化上限；下一步优先有界事务提交、增量快照，独立分析flush和缓存维护。
见 [Host不可变内容与快照复制优化](HOST_CONTENT_PREPARATION.md)，证据在
`/home/ss/build/prism/validation/host-content-preparation-20261016`。正式桌面未替换。

## 2026-10-16：Host局部重放与共享准备

保存f7eb071基线，f771df3/efadfdb分别实现保守命令/作用域剔除与渲染端共享准备。
完整GCC14 ARM64 267 ELF、WM字节不变；Pi相关67/67、12物理会话、两轮原生
103场景/104读回、480 motion通过。生产进程CPU均值−1.17%，UI CPU+4.31%，
root50→55/56帧，不能宣布显著整体提升。细化50帧发令8160→3770，准备加Replay
115.87→72.99ms CPU；flush仍173.06ms。轻量时间线定位340像素动画帧仍需约11–13ms
准备。下一步共享上游内容分析、减少快照/同步事务工作，再关联resolve等待。
见 [Host局部重放与共享准备](HOST_REPLAY_PREPARATION.md)；证据目录
`/home/ss/build/prism/validation/host-replay-preparation-20261016`。正式桌面未替换。

## 2026-10-15：Host stencil实现与flush/submit拆分

保留8048925基线；319499f/10fd287分别提交通用EGL stencil优先选择/回退与测试能力
对齐。GCC14完整267 ELF、WM字节不变；Pi相关65/65，12个物理会话、两轮原生
103场景/104读回、480 motion通过。生产A/B/A/B进程CPU均值−7.04%、耗时−2.85%，
UI CPU+2.96%。两trace157836条零丢失：root flush约211ms CPU，submit约0.2ms；
50帧1060次stencil清除，小范围R8/MSAA resolve有长墙钟，未证明是全屏复制或纯GPU
等待。下一步减少无关绘制/重复展开，关联小路径resolve和驱动等待；有界事务提交仍未
完成。供电沿既有有限RAM授权记录，正式桌面与系统库未替换。
见 [Host stencil实现与验证](HOST_STENCIL_IMPLEMENTATION.md)，完整证据在
`/home/ss/build/prism/validation/host-stencil-implementation-20261015`。

## 2026-10-15：Host Replay回退定位到EGL目标能力

保留 `host-replay-analysis-baseline-20261015`（362036b），生产仍f26e883/267 ELF，
仅仓库外计时与实验。14个物理会话、4份trace与恢复检查通过。实际Host stencil0，
像素测试pbuffer却请求stencil8；复杂region引出惰性裁剪准备。外包矩形实验像素失败，
清屏改写仅把CPU移到FillRect，均不采用。仅请求stencil8的生产负载A/B/A/B进程CPU
均值−7.65%、耗时−3.54%，修复面积不变；真实Wayland103场景/104读回通过。
Replay从约428降至115ms，但flush/submit CPU增至183ms，全部回退尚未闭合。
优先方案为通用EGL能力选择与实际格式验证、无stencil设备回退及测试能力对齐；尚未
改生产默认。供电沿既有有限RAM授权，28个边界读数中1个current_flags=5。
见 [Host Replay分析](HOST_REPLAY_ANALYSIS.md)，证据在
`/home/ss/build/prism/validation/host-replay-analysis-20261015`。

## 2026-10-15：Host结构损伤、区域事务与统一提交验证

保存 `host-transaction-baseline-20261015`；27b3a95/d3c1371/63e575b 分别提交结构化
局部损伤、框架持有的区域准备事务和单一许可回答；8922b15/f26e883 补准备完成检查与
裁剪测试预期。完整 GCC14 ARM64 267 ELF，WM 保持外部 wlroots 基线字节。
首轮63/64，旧Full断言修正后64/64；11个物理会话、720 motion、三trace与会话恢复通过。

生产 A/B/A/B：UI CPU均值−5.35%，修复像素−87.49%，但进程CPU **+15.18%**、耗时
**+3.13%**，保留旧性能基线。新增开销定位到Host root Render，补充计时约79%在
RasterReplay，尚未证明复杂裁剪的因果。ShowFeedback仍最长51.65ms；区域准备仍复制
保留节点，P2有界提交/回收尚未完成。motion p99未证明改善，不宣布整体优化定稿。
供电边界仍见0/5，沿已有有限RAM授权。正式桌面与系统库未替换。
详见 [Host事务实现与验证](HOST_TRANSACTION_IMPLEMENTATION.md)，原始证据在
`/home/ss/build/prism/validation/host-transaction-implementation-20261015`。

## 2026-10-15：Host绘制、修复与事务细化

保留4ca374a验收标签与07e9103完整267 ELF，仅增加仓库外诊断。Pi共7个物理会话、
四trace 217356条零丢失，前后载荷/系统wlroots映射/进程与VT恢复通过。
每warm10的30次内容Full已在两份补充trace中全部定位到命令数量改变即Full的回退；
另20次局部更新因稳定age=2继承上次全损伤，历史修复逻辑正确。不能跳过repair或移除
child接管/root clean屏障。同步ShowFeedback仍有40.85–73.93ms最大耗时。
下一步为结构化局部damage、不可变区域事务与有界提交、统一root/child准备结果。
这轮不是新优化性能验收，也未新增全套多事务交错或持续motion测试。供电仍沿既有
有限RAM授权。报告见[Host绘制与事务细化](HOST_DRAW_TRANSACTION_ANALYSIS.md)，证据在
`/home/ss/build/prism/validation/host-submit-analysis-20261015`。

## 2026-10-15：Host首轮实现与统一Pi验证

保存`host-implementation-baseline-20261015`；134aac8/a03f2ed/9ac2ac2分别提交普通帧准备、
反馈事务去重、child绘制缓存，07e9103补动画启停许可。GCC14完整267 ELF核验通过，
WM字节与291557f基线相同，继续使用外部wlroots。Pi相关60/60及8轮物理会话通过，
另有1轮脚本缺少hover输出环境变量的失败，证据保留、修正后重跑。

生产A/B/A/B warm10：Host UI CPU旧2193/2207ms、新1427/1518ms，均值约−33%；
进程CPU约−29%、耗时约−11%。hover+18次更新的诊断motion排队p99由17.296降至7.917ms。
但ShowFeedback仍最长38ms；root绘制40/41增至51/55次，修复像素均值约+23.5%。
P2有界提交、增量快照及GPU归因尚未完成，不宣称性能最终定稿或稳定60FPS。

供电仍0/5，沿已有有限RAM授权，未改正式桌面或系统库。报告见
[Host首轮实现](HOST_IMPLEMENTATION_VALIDATION.md)，完整证据在
`/home/ss/build/prism/validation/host-implementation-20261015`。

## 2026-10-15：Host分段计时与架构归因

固定291557f生产WM/外部wlroots与267 ELF；未改Host核心。仓库外GCC14源码镜像与
同源无观察器负载完成7个物理会话、720次持续motion；3份trace共271178条记录零丢失。
生产warm10 Host CPU2211/2249ms，诊断2397/2391ms，有6.3%–8.4%观察器扰动。

确认输入确认前强制完整FramePacket准备：hover两段140/118次候选全被消费，却仅29/14
个用于root Render；实际motion排队p99为6.559/17.296ms（后段叠加18次内容更新）。
10次反馈各有两次candidate Build，ShowFeedback最长76.308/60.359ms主要是CPU，
阻塞了已到达的焦点/cancel等事件；不能将其89.634/75.509ms等待称为motion延迟。
每轮200次646槽位快照、约45300次内容展开，支持修正Host内部职责和增量复用边界。

完整产物、输入/库映射、会话恢复与观察器校验通过；供电仍0/5，沿既有有限RAM授权。
方案见[Host架构计时](HOST_ARCHITECTURE_TIMING.md)，证据在
`/home/ss/build/prism/validation/host-architecture-20261015`。
不声称健康供电、稳定FPS、纯GPU或USB到光子验收；Glass全桌面与跨平台另行验证。

## 2026-10-15：外部 wlroots 与 WM 基线定稿

生产 `291557f` 恢复外部 wlroots，删除私有库构建/安装/RUNPATH，保留 P1/P3 与既有
WM 优化。旧版本标签 `wm-private-wlroots-baseline-20261015` 保存源码与补丁历史；
新功能基线 `wm-external-baseline-20261015` 固定本轮验收，非性能上限声明。
完整 GCC14 ARM64 267 ELF 哈希通过，安装树不含私有 wlroots 或测试，17/17相关测试、
6轮物理会话、2160输入及会话恢复/载荷核验通过；实际 maps 均为 Pi 系统 wlroots。

固定 Host/apps，旧fc6fcc5／新291557f／旧fc6fcc5 warm10 WM CPU为500/480/440ms，
elapsed为5.887/5.847/5.804秒，呈现189/194/188；仍未建立最新优化的稳定净收益。
输入三段CPU合计380/370/400ms，各段事件age p99<=1ms，最大3/1/2ms；并非USB到光子。
新WM下Host Pump线程CPU2205.765ms，客户端进程CPU2656.882ms；前者是后者的部分，
不可相加，也不能仅由总量断定关键路径。开始按独立线程/帧序列分析Host。
供电仍见current_flags 5/0，按此前有限RAM授权测试；不称健康供电、稳定60FPS或跨设备验收。

报告、完整manifest和原始结果：
`/home/ss/build/prism/validation/wm-external-baseline-20261015`。
正式桌面、系统库、电源策略未修改。原始基线和所有历史失败证据保留。

## 2026-10-15：WM P1/P2/P3实现与统一验证

保存`wm-portable-implementation-baseline-20261015`（4192407，生产fc6fcc5）。
6e1253f/633a2a9/c762cfc分别提交二维直接呈现、透明绘制依赖补丁、逻辑Capture；
最终6cade3c补齐crop回退与移出叶恢复，GCC14完整268 ELF。私有wlroots保留相同功能
配置并使用相对RUNPATH，可选安装，不替换系统库。首轮GPU断言证据保留，修正后
17/17及1项大尺寸补充通过，8物理会话、2160输入与恢复/载荷/实际库映射检查通过。

**没有建立整体性能收益。**同源库生产warm10 A/B/A CPU540/510/470ms，呈现171/197/192；
输入CPU380/390/370ms、事件age各段p99<=1ms。优化版落在基线波动内，不能宣称提速。
保留旧性能基线，建议下一步优先分析Host。P1对越界crop/半像素边界等回退；P3仅省纯
动画帧切换，Effects更新仍恢复原生采样。Blur、Host、输入/KMS、电源策略保持。
供电0/5仍有波动，沿已有有限RAM授权，非健康供电/FPS/端到端或跨设备验收。
详情见[WM第20节](WM_SURFACE_PRESENTATION.md#20-p1p2p3实现与统一验收2026-10-15)，
报告/完整校验：`/home/ss/build/prism/validation/wm-portable-opt-20261015`。

## 2026-10-15：WM跨平台渲染开销分析

保存`wm-portable-analysis-baseline-20261015`（b9e6ab6），生产fc6fcc5/267 ELF保持。
Pi仅作为验证设备；撤回下节将autosuspend调整作为实施优先级的建议，保留PM归因证据。
本轮四会话、720输入、两用户trace及内核trace无丢失，恢复与载荷校验通过。
生产warm10 CPU480/490ms、呈现192/192，诊断680ms，不能用诊断值宣称收益。
220次Project无完全相同输入；Group已有150次缓存命中。141次父窗口Project全部二维
轴对齐变换，占Project逻辑像素93.21%；建议优先验证直接合成Group纹理，省中间目标。
另有240次透明PREMULTIPLIED绘制（13.740ms CPU），以及Restore造成的中间damage
扩张；后者尚不能等同可避免的最终重绘。下一步方案、边界及统一验收见
[WM第19节](WM_SURFACE_PRESENTATION.md#19-wm跨平台渲染开销与实施方案2026-10-15)。
报告/校验：`/home/ss/build/prism/validation/wm-portable-20261015`。
未修改生产代码、Host、Blur、KMS或电源策略；未完成x86/其他ARM物理性能验收。

## 2026-10-15：WM CL尖峰定位到GPU运行时唤醒

fc6fcc5生产/267 ELF保持，仅外置诊断。六会话2160输入完整；用户态两trace零丢失，
独立内核trace无overrun/drop且清理恢复。12次慢CL累计140.014ms，其中runtime-PM
resume138.290ms（98.77%）；内核栈指向固件时钟/电源域唤醒。当前auto/50ms，未修改。
输出BO关联12/12且均非最新呈现buffer，atomic最大0.875ms。此前提出的保持auto、
50→250→50ms及500ms验证/部署建议已被上节跨平台方案取代，未实施该策略调整。
诊断warm CPU650ms、生产470/470ms，仅用于归因。保留现有Blur、Host和输入/KMS。
报告/校验位于`/home/ss/build/prism/validation/wm-cl-20261015`，见
[WM第18节](WM_SURFACE_PRESENTATION.md#18-cl长提交定位到runtime-pm唤醒2026-10-15)。

## 2026-10-15：WM离屏allocator与材质存储池

基线`wm-offscreen-baseline-20261015`；fe24c25/da8892b分别实现GPU离屏分配与8槽/
32MiB逻辑空闲存储池，fc6fcc5修正边界并接入GPU像素回归。完整267 ELF、Pi相关
17/17、六轮生产与两轮外置诊断通过，2880输入、两trace零丢失。warm10 WM CPU
500/450/500ms，呈现140/187/139帧；材质新分配10/0/10，绘制次数/像素量不减。
实际离屏UIF；诊断warm TFU消失，但scene CL提交仍有205.783ms累计长等待，下一步
关联sync/BO与输出buffer周转。保持输入/KMS、Host、Blur范围。供电0/5沿既有授权
记录，不称健康供电/FPS/端到端验收。报告及校验在
`/home/ss/build/prism/validation/wm-offscreen-20261015`，见
[WM第17节](WM_SURFACE_PRESENTATION.md#17-离屏分配与材质存储复用2026-10-15)。

## 2026-10-15：WM剩余输入/KMS/真实合成拆分

保留654d88d生产基线，仓库外两份诊断完成六会话、2880输入，四trace零丢失。
输入处理均值约0.116ms，atomic约0.151ms；动画长热点在scene内V3D TFU提交，
70次累计234.550ms，关闭timer后仍253.403ms。27个记录到的WM buffer均LINEAR，
其中1900×908的WM材质目标明确关联122.244ms TFU，其他部分仍未归因。
建议先分离离屏allocator并选择适合GPU采样的modifier，再做有限材质存储池；
输入/KMS和Blur范围保持。生产450/450ms与诊断580ms说明有测量扰动；原生timer
含CPU阶段，不能当纯GPU时间。供电仍0/5，沿既有有限RAM授权；恢复与完整哈希检查通过。
报告及实施方案在`/home/ss/build/prism/validation/wm-remaining-20261015/REPORT.txt`，
见[WM第16节](WM_SURFACE_PRESENTATION.md#16-剩余输入kms与真实合成拆分2026-10-15)。

## 2026-10-15：WM 硬件光标输出buffer复用

保留1436129基线，0d5043e先提交实现，654d88d修正新增测试所有权并补像素断言。
GCC14 ARM64完整266 ELF、相关16/16、六轮物理DRM对照通过。固定Host/apps仅换WM，
三段720输入下正常scene提交708/715降至112，复用607/607、失败0；WM CPU从
580/600ms降到450ms，减少约24%。事件age最坏值未稳定改善，warm10 CPU为
490/510/490ms，不能声称动画/整体FPS或端到端延迟收益。局部Blur边界保持。
供电仍记录0/5，沿既有有限RAM授权。256文件载荷/DSO/字体与六会话进程、VT/seat/getty
恢复通过；正式桌面与历史证据保留。完整报告和FINAL_CHECK位于
`/home/ss/build/prism/validation/wm-output-reuse-20261015`，见[WM第15节](WM_SURFACE_PRESENTATION.md#15-硬件光标帧复用已完成2026-10-15)。

## 2026-10-15：WM 硬件光标调度与交换链补绘分析

保存 `wm-scheduling-baseline-20261015`（9dd425e）；生产仍93b0a9a，未改生产行为。
仓库外诊断确认606次needs_frame来自硬件光标；605个无新增damage/动画/材质更新候选
帧仍构建scene。补充trace中616候选帧轮换两个buffer，93帧因旧buffer历史补绘
8,365,326像素。UpdateSceneGraph未制造额外损伤。建议严格限定的上次合成buffer复用，
保留正常page-flip和回调语义；本轮只给方案，未实现或宣称收益。
五会话、2880测量输入完整；三trace零丢失，载荷/DSO/字体与物理会话恢复通过。
生产前后CPU580/590ms、计时版680ms，测量扰动不能忽略。供电仍有0/5，沿有限RAM
授权，非健康性能/纯GPU/FPS验收。原生产构建、正式桌面和历史证据保持。
见[WM第14节](WM_SURFACE_PRESENTATION.md#14-硬件光标调度与交换链补绘定位2026-10-15)
和 `/home/ss/build/prism/validation/wm-scheduling-20261015/REPORT.txt`、`FINAL_CHECK.json`。
目标后仅补文档，另核非Markdown和原构建记录不变。

## 2026-10-15：WM 局部 Capture / Blur / Material

以 `wm-roi-baseline-20261015`（93fe1f0）冻结前轮基线，最终93b0a9a完成可信damage下
四阶段ROI；Capture用scissor保持完整几何，修复clip插值造成的1色阶差异。GCC14
ARM64完整265 ELF，相关15/15及六轮生产、两轮独立计时通过，2880输入完整。
真实Glass局部Material覆盖少93.72%，但WM CPU580/590/590ms、输入最坏age未稳定
优于回夹基线；Square无Blur路径warm10 CPU510/520/500ms。不能将覆盖减幅当整体提速。
诊断仍有Blur提交等待及独立SceneBuild驱动CPU尖峰；下一步先查输出调度和异步GPU
计时，保持ROI保守边界。供电仍见0/5，沿用户有限RAM授权，不称健康性能/FPS验收。
载荷、DSO/字体、进程及VT/PAM/seat恢复通过；正式桌面/原项目/备份保留。仅回收已
结束、已在WSL归档核对且无引用的本轮Pi临时RAM部署，未降低容量门槛。
见[WM第13节](WM_SURFACE_PRESENTATION.md#13-局部-capture--blur--material-实现与验证2026-10-15)
及 `/home/ss/build/prism/validation/wm-roi-20261015/REPORT.txt`、`FINAL_CHECK.json`。
此为目标后文档补记，另核非Markdown和构建记录不变，测试绑定93b0a9a。

## 2026-10-14：Glass材质细分与损伤传播方案

当前5f3b88455131完整265 ELF与上轮逐一一致；仅仓库外诊断构建。再次复现模糊前
CaptureSubmit29.600wall/29.595CPUms及30.458ms鼠标排队，整屏SceneCommit另有25.35ms
独立同步路径。依赖/纹理导入仅占首轮Effects CPU3.1%，不先加持久texture缓存。

完整决策记录中运动106miss分为53native与53下层generated-generation关联：后组实际为
Topbar采样的Notepad材质变化；fixed material变化0。首版方案是通用generated-material
有界damage history与保守采样范围传播，不相交才跳过重建。53项159.095ms为候选上界，
不保证全可省；未改生产策略。见[WM第11节](WM_SURFACE_PRESENTATION.md#11-glass材质细分与损伤传播方案2026-10-14)。

15段3600输入完整，记录零丢失，载荷/依赖/DSO/字体及恢复通过；多数flags5→5、末轮
原版5→0，沿既有RAM例外，非健康供电/FPS/USB-photon验收。正式服务与原项目保留。
报告与方案：`/home/ss/build/prism/validation/wm-effects-preblur-20261014/REPORT.md`。
目标后只补Markdown结果，另核非Markdown/index/构建记录不变，非新的目标测试。

## 2026-10-14：W4帧处理与鼠标尾延迟细分

未改生产性能策略；当前31d8fe86cf85完整265 ELF与W4最终逐一相同。仓库外诊断镜像
在Pi私有RAM完成DRM开合、单Square鼠标及完整Glass Dark三应用鼠标对照。
模态warm10父投影124次目标分配1442.67ms CPU，占WM Frame CPU56.2%；客户端
DisplayList18.8%、Snapshot13.9%，Layout主计算仅5.2%。不同过程/进程的嵌套时间不相加。

Glass原版鼠标age最大41ms，诊断精确send→handler最大34.681ms；同线程frame外
EffectsUpdate运行35.716ms且CPU35.708ms。重region约30.481ms集中在首个Blur之前，
两Blur1.452ms、无新分配；先继续细分依赖检查/capture提交，不能把它全归成shader慢。
虚拟输入未包含USB/libinput和光子，单Square未复现，未承诺健康60FPS。

首次trace满丢记录保留，外部logger扩容后完整重测；各轮payload/依赖/DSO/字体与回收
检查通过，正式服务/原项目/备份未改。端点电源5→5，沿既有有限RAM例外。
详见[WM第10节](WM_SURFACE_PRESENTATION.md#10-w4帧处理与鼠标尾延迟细分2026-10-14)和
`/home/ss/build/prism/validation/wm-surface-breakdown-20261014/REPORT.md`。
结果为目标后Markdown补记，另核其他源码/index/构建输入不变，非新的目标测试。

## 2026-10-14：W4实体视觉与独立成本

实体三窗Notepad无翻起定位为622px根clip拒绝含阴影的独立dialog导出，通用根窗口
边界修复后用户确认正常。WSL265 ELF最终81782f19e974，相关Pi7/7；材质11/11和
额外capability全0的真实Native降级1/1通过。生产保持一个当前契约，不改wlroots。

独立DRM/V3D/1080p60/compose/Square Light单Notepad的cold、warmup3、warm10、
idle/live8通过。warm10客户端CPU5529ms、Host4696ms、WM2750ms；111Build/90Layout，
32root+20child像素、98输出。WM滚动frame wall P50/P95为33.79/53.93ms，非动画FPS/
纯GPU/warm专属分布。电源flags5→5，沿用户再次确认的有限RAM例外，非健康基线。
下一步按Host与WM分项测量/分析/用户确认推进，未接额外缓存或改生产性能策略。

全量/单项依赖、图形DSO与字体一致；物理VT/PAM/seat/原会话恢复，正式VNC/原项目/
备份未改。初始实体失败和测试夹具/取样错误保留。详见[WM第9节](WM_SURFACE_PRESENTATION.md#9-w4实体视觉降级与成本2026-10-14)与
`/home/ss/build/prism/validation/wm-surface-w4-20261014/dialog-boundary-fix/REPORT.md`。
目标后仅补Markdown结果，另核其他输入不变，非补记后的新构建/新目标测试。

## 2026-10-14：窗口投影迁至WM

W1–W3完成：同Host/Scene/render worker与Wayland连接导出独立标准dialog，WM对最新
客户端buffer进行整体运动；旧客户端任务投影生产链已移除并封存，RasterPolicy暂缓。
最终WSL GCC14 ARM64完整265 ELF，冻结指纹5047651c496b；Pi专项42/42、带真实
Square Light控制通道主题的Notepad4/4与Provider14/14通过。记录实际WM投影/输入门禁、
独立子像素/root屏障、真实业务IO与关闭恢复，不用duration睡眠冒充完成。

父同尺寸activation配置、root-only输入误用、多owner模态焦点与系统拖动按钮序列均
已修正/回归；旧重复CloseFocused测试迁移为关闭实际dialog并保留草稿。此前失败日志保留。
units56项170,523,618字节、native28项32,201,967字节前后/单项依赖及指定DSO/字体
一致，native进程、WM和短目录回收。供电端点仍见5→0，沿既有有限私有RAM授权，
不称连续健康或独立性能基线。正式桌面未替换；实体视觉、全主题与新链路帧成本待W4，
不冒称历史全套或旧损伤根因闭合。风格621生产/264测试、最大694行与diff通过。

见[WM方案与结果](WM_SURFACE_PRESENTATION.md#8-冻结构建与目标结果2026-10-14)、
[D8第24节](DSL_D8_VALIDATION.md)及
`/home/ss/build/prism/validation/wm-surface-summary-20261014/REPORT.md`。
目标后仅补Markdown结果，另核非Markdown/index/构建资源不变；非补记后的新目标测试。


## 2026-10-13：D8b17 B3 严格原生隔离保留

最终WSL GCC14 ARM64完整263 ELF，冻结指纹bfa7068bf166；Pi严格像素exact、相关
36/36，真实Notepad默认关闭与测试显式ExactIsolation各4/4。生产默认Disabled，缓存
只在Renderer内持有nativeGPU纹理；预算/在途/失败/资源与目标失效已实现。
独立重绘的大坐标RRect误差经外部9case/27RGBA定位后，改为原生保留，不放宽阈值。
实际Notepad247Render/338候选全部策略回退，0hit，不能称其翻起已有收益。

独立可缓存1080p合成负载的settled三配对：CPU P50 1.857→0.888ms、含glFinish完成
wall9.381→3.917ms；非pureGPU/KMS/FPS。真实透视RasterPolicy仍待确认。payload前后/
单项依赖/四DSO/字体一致，native WM/进程/短运行目录回收，正式服务/原项目/缓存/
sessions/Windows备份未改。电源端点多5→0，既有有限RAM授权，不称连续健康；settled
成本run前0。风格/行数/goto/diff通过，不冒称历史全套或旧SIGILL已闭合。
见[设计与结果](RETAINED_PAINT_DESIGN.md#115-本轮结果与下一项)、[D8第23节](DSL_D8_VALIDATION.md)
及`/home/ss/build/prism/validation/paint-b3-summary-20261013/REPORT.md`。
目标后仅补指定Markdown结果，另核非文档输入/index/构建资源不变，非补记后新测试。


## 2026-10-13：D8b16 B1/B2 实施

按用户确认实施通用不可变 PaintContent/PaintInstance；沿用 DisplayList 单一帧入口，
Scene/任务/popup 与 CPU/GLES、资源、损伤消费者同步迁移，独立参考仅在 tests。
B1/B2已完成：WSL GCC14完整构建261 ELF，Pi专项35/35、真实Notepad headless
Wayland/V3D四场景4/4；CPU/GLES各自与独立参考像素exact。首次测试夹具SIGSEGV与
归档stderr污染保留并已修复；仅新测试ELF改变，原生应用没有重跑。两轮payload/依赖、
四DSO/字体核对一致，进程/运行目录与WM回收。端点current_flags均0，正式环境未改。
无GPU像素缓存/opaque/新FPS或实体屏视觉批准，不是历史全套。验证指纹0bb42722f6ff；
目标后只补Markdown，另存非Markdown/index/构建资源不变证明。详见 [实现边界](RETAINED_PAINT_DESIGN.md#10-b1b2-实现边界2026-10-13)
和 [D8第22节](DSL_D8_VALIDATION.md)。

## 2026-10-13：D8b15 内容复用与 WM 合成补证

提交29fd202在WSL GCC14 ARM64完整构建258 ELF，生产源码未改；两份仓库外观察器
重新编译，Pi只运行有界私有RAM采样。v1原始功能1/2（冷打开失败）保留；v2原始
动画功能2/2、warm12/12，但内容日志到64MiB上限，新增诊断仍1/2，不能称整轮通过。

完整前缀三个warm段24packet、20任务builder帧，内容/内部呈现逐值重建一致；owner
21相邻变化13未变/8改变，大量revision或输入变化非像素变化。稳定工具栏/文档区
分别仅10/0glyph、文档为空，不声明重文字缓存收益。v2的14严格GPU/fence帧证明WM
整屏repair、底色无blend+客户端纹理blend、opaque为空；capture/blur/material增量0。
WM完成跨度约6.3ms、CPU约0.66ms；额外场景采样CPU约12.63ms，非无扰动性能基线。

两轮30项payload前后、单项依赖/五DSO/capture一致，trace/进程/VT1/seat/getty/原sessions
恢复，正式服务/原项目/旧缓存/备份未改。端点电源混合5/0，沿既有RAM授权执行。
B未实现：先确认通用内容/呈现契约和直绘等价，再做质量/预算有界缓存；opaque独立
验证。见[提案](RETAINED_PAINT_DESIGN.md)、[D8第21节](DSL_D8_VALIDATION.md)与
`/home/ss/build/prism/validation/retained-paint-detail-analysis-20261013/REPORT.md`。
目标后只有文档补记，另核非Markdown输入，不称补记后新构建或历史全套通过。

## 2026-10-13：D8b14 局部 opacity 边界与同 ELF 实测

A已实现通用入组局部ink、安全投影与保守回退，未接入GPU缓存B。WSL GCC14完整
构建258 ELF；最终测试构建指纹
`1bc6b1070e13cd96693c2203d0942be7855c003fccafe73964fd9365d79ac068`。
Pi原生/GPU5/5；同ELF full目标归因中panel2048×1536→1024×512、6job→5job，
逐帧client串行约21→13.7ms，加WM约27–28→20.1ms（有观察器、非pureGPU）。
minimal去除重观察器后整体2/2、warm12/12；仍有约50ms交付间隔，未达到稳定60FPS。

full整体1/2（旧分支冷失败保留）、warm12/12；两轮30项payload前后与DSO/capture
一致，独立trace/进程/VT1/seat/getty/sessions恢复。minimal case四端点电源为0，
外层仍见5，非连续健康基线，沿既有RAM授权执行。正式服务/原项目/缓存/备份未改。
极端放大圆角AA三路证明新旧exact，最终仅改新test的放大图元，257其他ELF及生产库
不变；旧失败与test-only proof保留。最终构建后仅文档补记，另核非Markdown输入。

下一步根据owner全窗口重绘与WM成本讨论B，不冻结live内容。见
[D8第20节](DSL_D8_VALIDATION.md)和
`/home/ss/build/prism/validation/opacity-bounds-summary-20261013/REPORT.md`。


## 2026-10-13：D8b13 四重作业归因与透视层边界

WSL GCC14完整构建257 ELF与D8b12相同，冻结指纹
`071a079e73d87c7d9c9a170db7665d5aead90b692421c8d91d502f2ae2ae4c15`。
Pi Square Light/DRM/V3D/compose/1080p60的22严格Intermediate帧中，四重项对应
owner离屏、owner输出合成、panel离屏、panel输出合成；离屏2048×1536为精确附件链，
默认输出1080p为强候选，WSI直接身份/部分GL入口缺口保留。

panel阶段内116命令/223glyphs稳定，但透视取消tight hint，600×360可见卡片使用
逻辑全窗口层与2048×1536 backing；owner展开内容实际变化，不能一起冻结。
下一项A待确认：先修通用局部ink/投影边界并复测，再决定GPU内容复用。未改生产优化。

两轮各30项payload前后/单项依赖/五DSO/capture核对一致。v1wrapped通过/control冷失败；
v2两整体冷失败保留，后续12/12原warm门禁单列通过。仅外部preload重建，v2同线程
有界CPU命令复制342主RCL+342generic完整；trace loss0、全局配置/实例/进程/VT1/seat/
getty/原sessions恢复。非GPU结果读回或无扰动性能对照，电源端点混合5/0。
正式服务/原Pi项目/缓存/Windows备份未改，历史全套/视觉/Glass/KMS/冷flush未冒称完成。

见[D8第19节](DSL_D8_VALIDATION.md)与
`/home/ss/build/prism/validation/notepad-target-summary-20261013/REPORT.md`。
目标结束后仅补四份Markdown，源码非Markdown/构建/资源/index另核对，不称补记后新构建。
下文D8b12方案由本节的新证据细化。


## 2026-10-13：D8b12 Notepad 串行GPU成本与优化提案

WSL GCC14 ARM64完整构建257 ELF与前轮字节相同，冻结指纹
`4e977161c1e804206bf2f27f570412af527c0504e38f43f10af09065f8283608`。
Pi实际DRM/V3D compose/1080p60完整kernel-on轮**2/2**动画功能通过；28严格中间帧
全部六个串行client render job，WM明确依赖末finished fence后序执行，串行和约
**27–28ms**（client约21ms、WM约6ms），超过60Hz预算。不是纯GPU execution时间。

原严格三case冷展开无中间帧失败保留；独立continuation不放宽最终功能门禁，只继续
采样，off1/2、on2/2通过，24warm segment原门禁通过。冷flush曾CPU266.593ms，
单列准备问题。部分delta2仍需atomic arm/latch证据，不能宣称全部miss已解释。
下一项待用户确定：通用GPU retained paint layer有限对照；生产优化尚未实施。

五轮29项payload前后、单项依赖/五DSO/capture一致；完整on trace19,409/20,121记录
无丢失，私有实例与全局trace状态、owned进程/VT1/seat/getty/原sessions回收恢复。
电源端点混合0/5，按已有私有RAM授权执行，非连续健康基线，不推断on/off观察器开销。
正式服务/原项目/旧缓存/Windows备份未改；不是历史全套、视觉或全桌面60FPS验收。

见[D8第18节](DSL_D8_VALIDATION.md)及
`/home/ss/build/prism/validation/notepad-sync-summary-20261013/REPORT.md`。
目标结束后仅补记Markdown，非Markdown/构建/资源/index另行复核，不称补记后新构建。
下文D8b11“待用户确认”由本节接续。

## 2026-10-12：D8b11 Notepad 许可与呈现相位

WSL GCC14 ARM64完整构建257 ELF，与D8b10逐字节相同，Ninja无新增工作；当前源码
指纹`3f6cceca0ff20727cd08beb8ff958ae85b154e54031c6e1abbb7246c78e38d08`。
本轮仅增加仓库外诊断，没有新的生产优化。Pi实际DRM/V3D、compose、1080p60、
NO_MODIFIERS=1，两轮共**8/8**Notepad专项功能用例通过。Glass仍即时降级。

首次机会交付打开约14ms、关闭约43ms，稳态通常约0.1ms；打开Build有3–4ms CPU，
关闭稳态无Build仍有长呈现间隔。真实feedback串联显示：WM已收到buffer、CPU commit
约0.6ms，actual仍可能delta2；不能用Build或固定UI许可税解释全部约30FPS。
下一项待用户确认：有限GPU就绪/DRM同步相位诊断，再确定单项修复。

每轮27项payload前后全量、五DSO和单项依赖一致；计时不哈希/轮询。各轮case八端点
current_flags均0，但v1 capture边界、v2外层初始出现5；按已有授权私有RAM执行，
功率分层保留，不称连续健康基线。回收owned进程、恢复VT1/seat/getty/原sessions，
未安装/替换正式服务或删原项目/缓存/备份。观察器缺口与相邻Swap内唯一BUFFER的
顺序候选限制保留；不是历史套件、视觉批准或纯GPU时间验证。

见[D8第17节](DSL_D8_VALIDATION.md)与
`/home/ss/build/prism/validation/notepad-phase-summary-20261012/REPORT.md`。
目标运行结束后只补记Markdown，另核对非Markdown/构建/资源/index输入；不称补记后
新构建。下文D8b10“相位待细分”由本节接续。

## 2026-10-12：D8b10 scanout 策略与实体复测

已实施 [WM_RENDER_POLICY](WM_RENDER_POLICY.md)：集中 typed 启动配置与
`--scanout auto|compose`，默认 auto、Pi 显式 compose，只转发给 WM；不改应用/DSL、
visibility、modifiers 或帧许可。WSL GCC14 ARM64 新完整构建成功，257 ELF，未提交
输入指纹 `9e5ff7f49553c0140f435bf5cb61ab63c5af32d6590518607b0032ab96d6c1b3`。

Pi unit **3/3**、实体 DRM/V3D **8/8**，compose/auto 两个真实会话均通过。
1080p60 continuous 同负载 control/wrapped，compose **240/240 swap/4秒**、KMS
P95 **16.668ms**；auto **121/121**、**33.336ms**。WM scene commit CPU P95
**0.910/6.043ms**。真实三应用、四 Shell、主题/明暗、committed resize、有限静置
与正常退出回收通过；原 VT1/seat/getty/sessions 恢复。

复杂 Notepad Square opening KMS 中位仍约 33.33ms，WM commit 已短，客户端
render/flush 墙钟存在尾部；不能只由尾部推断全部 30FPS 原因。下一轮先细分客户端与
帧许可/呈现的相位，再确定方案。Glass 仍即时降级，未开放其动画或承诺全桌面 60FPS。

各轮 payload 前后全量、单项依赖和实际 DSO 核对一致，计时不扫描；健康端点均
current_flags=0、历史 0x50000。两次计时前工具失败及修正证据保留。完整构建证明
已归档，后续 staging 只重查当前源码与选中产物，不重复读未使用 ELF。未打包/安装、
改正式服务或删除 Pi 原项目、缓存及 Windows 备份。

见 [D8 第 16 节](DSL_D8_VALIDATION.md)、
`/home/ss/build/prism/validation/scanout-policy-summary-20261012/REPORT.md`。
文档在目标运行结束后补记；非 Markdown 输入另行复核，不称补记后新全量构建或
历史全套回归通过。下文 D8b9 的“待确认”是当时状态，现由本节接续。

## 2026-10-12：D8b9 实体 30FPS 原因定位

在 WSL 用冻结 `f9b30fb` 输入构建仓库外观察器，Pi 实际 DRM/V3D、1080p60 七个短轮
**14/14** 专项 control/wrapped 用例通过；生产代码、正式服务及安装包未改。
CPU 分区与精确 wlroots DSO 核对后发现下游 SPB 提前纹理获取、primary/overlay
直出尝试，不能只用官方 0.18.2 源码解释残差。

复用同一 observer ELF，仅 WM 设置 `WLR_SCENE_DISABLE_DIRECT_SCANOUT=1`，随后
移除开关恢复默认，**control/wrapped 均 30→60→30FPS**，4 秒 swaps 121/240/121，
KMS P95 **33.337/16.669/33.336ms**，backend seq +2/+1/+2；Scene Build CPU P95
**5.909/0.632/5.702ms**。关闭直出尝试仍是 V3D/GLES GPU 合成。NO_MODIFIERS=0
先行对照无改善，visibility 实验未运行。当前仅定位策略边界，未证明某条 fence 或
overlay 单独原因，也不承诺所有真实应用 60FPS。

首轮 21、其余 22 文件整轮前后相同，单项只查依赖，计时不哈希/IPC 轮询；实际五类
图形 DSO 与 sysroot 一致，全部记录电源端点 current_flags=0、历史 0x50000。
私有进程/tty8 scope 回收，原 VT1/seat/getty/sessions 恢复；原项目/缓存及 Windows
备份保留。GPU timer 仅混合跨度，actual/receipt 偏差及失败分析/捕获派生证据均保留。

**下一生产方案待确认：**集中配置 WM/backend scanout 策略，Pi 先采用已验证 GPU
合成基线，再做真实应用、任务/材质与同条件性能复测。见 [D8 第 15 节](DSL_D8_VALIDATION.md)
及 `/home/ss/build/prism/validation/drm-cost-summary-20261012/REPORT.md`。
生产构建仍绑定 `0249e9ac967b90116bb33bcc2cd2f9bf9819ffe502d5bbdb1b61cc4880206537`；
补记文档后另存非 Markdown/链接输入不变证明，不称新全量构建或历史全套回归通过。

## 2026-10-12：D8b8 实际交互、动画与 DRM 提交成本

已提交 `f9b30fb`，WSL GCC14 ARM64 完整构建绑定干净源码指纹
`0249e9ac967b90116bb33bcc2cd2f9bf9819ffe502d5bbdb1b61cc4880206537`，256 ELF。
仓库外诊断与分析未改生产；Pi headless 三轮通用/Notepad **24+12**、实体 DRM
一轮通用/Notepad **8+4**，共 **48/48** 原生用例通过，先行 smoke 单列。
每轮 28 文件前后全量核对一致，单项只校验依赖；计时不哈希/轮询。
端点均 `0x50000/current_flags=0`，原始证据已回读；两个 DRM 会话回收并恢复原 VT、
seat、getty 与 sessions，未改正式服务、Pi 原项目/缓存或 Windows 备份。

HDMI-A-1 为 1920×1080@60Hz、真实 V3D。**通用连续动画 KMS 间隔约 33.333ms**，
control/wrapped 均 121 swap/4 秒，不能以 headless 约 16ms 的合成事件声称实体 60FPS。
DRM WM scene commit CPU P95 **9.953ms**，动画数值采样仅 **0.017ms**；真实 Notepad
展开/收起 WM commit CPU P95 **14.407/14.012ms**，动画帧均全窗口修复。
Glass 按现有契约即时降级，未计作翻起动画通过。DRM 使用 NO_MODIFIERS=1，尚未
隔离格式策略影响；CPU/wall 不是 GPU 时长，通道 receipt/answer 包装仍未覆盖。

下一项建议先拆 DRM 合成/提交和 callback/opportunity 呈现节奏，再讨论任务 retained
layer；提前 Build 和 shader cache 优先级较低。**等待用户确认方案，尚未改生产。**
见 [D8 第 14 节](DSL_D8_VALIDATION.md) 与统一报告
`/home/ss/build/prism/validation/frame-cost-summary-20261012/REPORT.md`。
文档补记后复核 1,161 个跟踪的非 Markdown 输入；本轮不是新全历史回归或补文档后的
新全量生产构建。此前失败/SSH 中断和静态证明的身份补证均独立保留，不修改计时结果。

## 2026-10-12：D8b7 有限 Skia shader 缓存实验

用户确认 C 后，WSL GCC14 ARM64 重链接冻结 D8b5 对象/库及仓库外测试包装；
生产源码、官方 Skia 和正式桌面未改。Pi 私有 Wayland/V3D **28 组/31 应用**与
一个 prime 通过，覆盖三轮 none/GLSL/binary miss/hit、同进程新建不共享 Context、
坏条目和驱动拒绝后的同 program 源码恢复。所有端点 current_flags=0，整轮前后
35 文件/28,436,920 字节相同，单项仅核对依赖；原始数据与 Prism blob 已回读校验。

首 Preview Render CPU none/GLSL hit/binary hit 中位 **87.61/75.74/73.89ms**；binary
装载约 18.51ms CPU，program 外仍有编译，不把前轮 53ms 上界称净收益。三轮配对
Master 改善 GLSL/binary 约 **10.71/9.28ms**，binary 有一次墙钟回退。文件约
**50,328/190,300 字节**。用户已确认保留实验、暂缓生产接入；完整启动收益约
2%/3%，下一轮先测实际交互与连续动画的逐帧成本，再确定优化方案。
当前文件全部在 tmpfs，未验证 SD 卡耐久性或断电恢复，不引入生产落盘实验。

生产指纹仍为 `6b9c3d5f654d2a510d50dd069ad2f1f5591790b7394a52e62c82c1dcb5160120`，
1,163 个非 Markdown 输入复核一致；测试 ELF、namespace 与 SDK/实际驱动哈希独立
归档。见 [D8 第 13 节](DSL_D8_VALIDATION.md) 和
`/home/ss/build/prism/validation/shader-cache-c4d0f96d3da23701-20261012T050748Z/REPORT.md`。
不是新实体屏、动画 FPS、全历史套件或新生产构建。正式服务/原项目/缓存/会话与
Windows 备份未改。

## 2026-10-12：D8b6 完整启动链与 GPU/安装分项诊断

本轮只测量与分析，沿用 D8b5 冻结生产输入，未实施 C。WSL 仓库外 GCC14 ARM64
测试包装重链接与 Pi 主矩阵并行；Pi 两个计时轮串行，direct/生产 launcher/分项共
**62 组/88 应用**实际 Wayland/V3D 运行通过，三个 prime 单列。前后 37/38 文件
一致，单项仅检查依赖，计时不哈希；私有进程回收，证据已回读。

主矩阵 direct 24 组端点均 current_flags=0；pool 22 组 0→0，另各一组 0→5、5→0。
分项 13 组 0→0、最后 warm 双应用 0→5。按用户既有私有 RAM 授权执行，异常分层，
未调整全局门禁；端点无告警不代表连续电源/频率保证。

Direct 单应用请求→Preview 冷/预准备约 **231/162ms**，Master **336/270ms**；
完整新进程→Master 都约 393–394ms，准备前移不等于消除工作。首 Preview 约
**93ms 墙钟/90ms CPU**；program 内 binary cache 可触及工作上界 **53.2–53.5ms CPU**，
实际 binary 能力已确认，往返/命中/净收益尚未验证。Master 安装约 **53ms 墙钟/
12.6ms owner CPU**，ACK 通道并非新瓶颈。下一项建议有限缓存实验，待用户确认。

生产身份仍为 `6b9c3d5f654d2a510d50dd069ad2f1f5591790b7394a52e62c82c1dcb5160120`；
复核 1,163 个非 Markdown 输入一致，诊断源码/链接输入/参数/ELF 独立归档，不宣称
补记文档后的新全量构建。记录见 [D8 第 12 节](DSL_D8_VALIDATION.md)，主报告：
`/home/ss/build/prism/validation/flow-cost-8da769585237f5a5-20261012T042919Z/REPORT.md`。
正式服务/原项目/缓存/会话及备份未改；不是新的全历史套件、实体屏或动画 FPS 验收。

## 2026-10-12：D8b5 驱动库准备与 Master 提前派发

按用户确认实现 A/B，C 未实施。每个最终 worker 在字体/SDK 准备后显式尝试 EGL
client-extension 查询，不建连接/Context/窗口，可选失败保留冷路径。Master/Feedback
纯 CPU 准备提前至 Preview Scene Committed，安装和业务仍等实际 Preview presented，
提前错误保留 Preview；deferred 仍等 MasterPresented。

WSL GCC14 ARM64 增量构建完成全部目标，**256 ELF**；Pi 私有 RAM **17/17** 专项
条目通过（13 CPU/SDK、真实 Host 19 场景、Notepad 4 场景、两个成本探针）。旧冻结
副本基线与构建并行；新旧各采直接启动 7 组/8 应用、生产池 6 组/6 应用，prime 单列。
旧 37 文件/30,930,014 字节、新 190 文件/136,439,669 字节前后一致，单项只校验
依赖，计时不哈希；全部私有进程回收，证据已回读。规范检查 592 生产/246 测试通过。

提前派发顺序已验证；待命 PSS **4.61 → 19.31 MiB/worker**，新准备约 68ms。
新旧计时轮电源端点在 0x50005 与 0x50000 间变化，按用户既有私有 RAM 授权继续。
生产预热混合中位变慢，只有一对无当前告警样本，不能推导稳定提速或代码退化；
补池与首帧存在并行成本，未另改策略。详见 [D8 第 11 节](DSL_D8_VALIDATION.md)。

构建冻结指纹 6b9c3d5f654d2a510d50dd069ad2f1f5591790b7394a52e62c82c1dcb5160120；
基于 e683516 未提交工作区，不以 HEAD 代表构建。报告：
`/home/ss/build/prism/validation/owner-cost-6b9c3d5f654d2a51-20261012T040453Z/REPORT.md`。
正式服务/原项目/缓存/会话及备份未改；这不是新实体屏、全历史套件或动画 FPS 验收。
文档在运行后补记，保存冻结源码重建/非 Markdown 输入不变证明；新部署仍须重建
绑定完整当前源码指纹。

## 2026-10-12：D8b4 EGL 与 Preview 首帧诊断，生产方案待定

本轮仅分析：WSL 用 D8b3 冻结输入重新链接仓库外测试包装，原项目 ELF/生产输入不变，
不是全量项目重建。Pi 私有 Wayland/V3D 主轮 7 组/8 应用、缓存/trace 4 组/4 应用均完成，
这两轮供电均 0x0；各轮 33 文件前后全量校验一致，单项仅核对依赖，证据回读 WSL。
首次错误 socket 失败保留并回收，不计入成功。

GetDisplay 中位约 **54ms 墙钟/54ms CPU**，trace 确认加载 Mesa/Gallium/LLVM 等依赖。
Preview 首 Render 约 **93ms/90ms CPU**，其中 flush 约 **84ms/81ms CPU**，包含 GL
Compile/Link 约 37ms CPU。已有 Mesa/native cache 会影响冷首帧；新私有 cache 一次观察
约 **243ms/239ms CPU**。这些是启动成本，不是 GPU 完成时间或稳态动画 FPS。

另四组 EGL client-extension 查询入口实验完成，查询成功且后续 GetDisplay 很短；
查询自身仍有成本。**该轮出现当前 0x50005/current_flags=5**，按用户既有授权继续，
只作为入口行为证据，不同无告警轮次推导提速。没有改变全局供电门禁或正式服务。

每个 idle Host 驱动库准备、Master 纯 CPU 提前派发、有限 shader cache 与安装链复用
当时均只是候选；后续用户确认 A/B 并完成 D8b5，C 仍待讨论。详见
[D8 第 10–11 节](DSL_D8_VALIDATION.md)。
报告：/home/ss/build/prism/validation/gpu-cost-7147813ea95874df-20261012T032014Z/REPORT.md。
保留独立诊断身份与生产输入不变证明；后续新部署仍须重建绑定完整当前源码指纹。

## 2026-10-12：D8b3 Catalog 摘要复用与组件缓存决策

用户确认后实现每个冻结 Catalog 的线程安全惰性摘要复用，保留 canonical 字节、
注册变更、异常可重试与来源/内容锁契约。WSL GCC14 ARM64 全量 **254 ELF**；Pi
**32/32 相关功能门禁**（30 CPU/SDK、真实 Wayland/V3D Host 19 场景、Notepad 4 场景）
通过。这里是当前专项计数，不等同于旧迁移 31/32 的整套重跑。

旧冻结副本同配置基线与 WSL 构建并行；新轮功能后独立三轮启动 **24 组/36 应用**及
CPU **45 单元/9 对 Catalog** 成功，runner 共 34/34。旧副本 186 文件/155,175,686 字节、
新副本 204 文件/190,931,262 字节前后一致，单项只核对依赖，所有供电采样 0x0。
归档已回读校验，正式服务、Pi 原项目/缓存/会话及 Windows 备份未修改。

重复摘要 CPU 中位 **18.598ms → 0.945µs**；首次摘要 **25.253ms** 仍需真实计算。
双 worker 未准备单应用请求→Master 中位 **545.62ms → 361.87ms**，相邻顺序轮次
不代表稳定提速比例或 FPS。组件缓存暂缓：重复 critical CPU 收益上界仅约 18.42ms，
且角色/来源身份与预算不能复用旧完整输出。下一轮先拆 EGL/首帧的实际成本来源。
详细契约、数据与边界见 [D8 记录第 9 节](DSL_D8_VALIDATION.md)。

冻结指纹 0b11d2874989d20016bee9c8023f3ebf85825c8e76ae6a94b612cd63d1ccba22。
报告：/home/ss/build/prism/validation/owner-cost-0b11d2874989d200-20261012T025648Z/REPORT.md。
规范检查通过。本轮不是新实体屏或动画 FPS 验收；文档在验证后补记，
保存非 Markdown 输入不变证明，后续新部署仍须重建绑定完整源码指纹。

## 2026-10-12：D8b2 Preview 通道与分项成本

按用户确认收尾 Preview 已完成编译 channel，发布结果保活至安装，移除无消费者的容量
通知 FD。WSL GCC14 ARM64 全量 253 ELF；Pi **14/14 功能门禁**（12 个 CPU/SDK、
真实 Wayland/V3D Host 19 场景、Notepad 4 场景）通过。新增生命周期测试覆盖 6 场景。

独立三轮启动矩阵 **24 组/36 应用**实际完成，target 汇总写入成功；另采串行 CPU
分项 45 单元、9 对 Catalog 诊断。186 文件/155,175,686 字节整轮前后一致，单项只检查
声明依赖，供电均 0x0。初次测试夹具缺少 app_id 的失败保留，修正后使用新的冻结副本。

owner poll 单应用中位从前轮 1161–2177 降至本轮 86–93；两轮条件不是随机 A/B，
不推导稳定提速比例。Catalog 摘要每次 CPU 中位 18.64ms，15 个前端单元重复计算；
当时建议冻结 Catalog 实例内复用摘要，随后用户确认并完成 D8b3（见上），未实施模板或来源缓存。
详细指标、边界与方案见 [D8 记录](DSL_D8_VALIDATION.md)。

冻结指纹 fbcc077b6c302d09da115b01dc575bb25f93f70949136b3f9e080a09604fbeeb。
报告：/home/ss/build/prism/validation/owner-cost-fbcc077b6c302d09-20261012T023325Z/REPORT.md。
正式桌面、原项目/缓存和备份未修改，无新实体屏或动画 FPS 验收。
文档在原生回归后补记，后续新部署必须重新绑定完整构建指纹。

## 2026-10-12：D8b1 owner 计时与上传等待

WSL GCC14 ARM64 全量构建 251 个 ELF，Pi 私有冻结副本实际运行 **12/12** 相关门禁，
其中真实 Wayland/V3D Host 19 场景、Notepad 4 场景通过。UI 自身 poll 与线程 CPU
分开计时；上传等待不启动空工作预算，消费完成事件后交回 Host，保留取消与控制唤醒。

另采三轮 24 组/36 个计时应用样本。原汇总超 8 MiB 限额而失败，末尾全量校验已补做；
失败记录保留，所有单组记录回读 WSL 后重建汇总。测试探针修正为引用单组文件，
24 组离线重放验证等价，后续完整构建的 251 ELF 与 Pi 已测构建相同，不冒充重新原生执行。
183 文件/136,389,623 字节整轮前后一致，单项只检查声明依赖，供电均为 `0x0`。

后续诊断前 Pi 重启清除了 tmpfs 副本，证据已在 WSL 保存；正式桌面、原项目与备份未改。
当时下一轮待确认 Preview channel 收尾，之后已完成 D8b2（见上）；编译缓存和
分项成本仍未收束。详见 [D8 记录](DSL_D8_VALIDATION.md)。
报告：/home/ss/build/prism/validation/owner-cost-63a3567bc9b03ca1-20261012T020429Z/REPORT.md。

## 2026-10-10：D8a 实体屏与启动基线

D7c1–D7c3 已提交 `e683516`；WSL GCC14 ARM64 完整构建绑定干净提交，记录 250 个 ELF。
独立私有 tmpfs 会话在 seat0/tty8 使用 DRM/libinput/V3D 4.2.14.0 输出到 HDMI-A-2、
1920×1080@60Hz。用户确认实体屏与真实应用操作正常；8 种材质/配色同步、不存在主题
拒绝保留和 1080p↔720p 尺寸恢复通过，应用实例不重启，最后恢复 Glass Dark。

另行运行 8 组直接 Host + 8 组 launcher 冷/预准备启动配置，各一轮，取消、关闭和回收
通过。实体屏轮 77 文件/25,618,664 字节、成本轮 79 文件/39,064,989 字节前后校验一致，
单项只检查声明依赖。供电均为 0x50000/current_flags=0，原远程会话保持运行。

临时实体屏服务最长两小时，未持久安装、替换正式桌面或操作原项目/缓存/备份。
首次 runner 的应用 ID 错误及回收记录保留；该次失败不计入成功结果。成本测量使用
headless V3D，与继续运行的两个桌面共享硬件，不能作为独占性能、动画 FPS 或输入延迟。
DSL 编译/缓存/持有字节分项及剩余环境条件待 D8b，见 [D8 记录](DSL_D8_VALIDATION.md)。

实体屏报告：/home/ss/build/prism/validation/physical-24fb398ce70f2972-20261010T111445Z/REPORT.md。
成本报告：/home/ss/build/prism/validation/startup-24fb398ce70f2972-20261010T112016Z/REPORT.md。
冻结指纹 24fb398ce70f29729afa1a8f3a69ccd6dcf9cc896e404763ec7da7351c9fd21e；
文档收尾后另存非 Markdown 输入不变证明，后续部署需重建绑定完整指纹。

## 2026-10-10：D7c3 作者工具、Skill 与旧 AOT 清理

WSL GCC14 ARM64 构建 250 个 ELF，Pi 运行冻结副本期间并行复建成功且摘要一致。
专项 10/10，相关完整 82/82（79 个 CPU/SDK、3 个隔离 Wayland/V3D，场景 19/14/4）。
独立 starter ARM64 构建通过；新安装暂存 81 个生产文件，不含旧 AOT 工具和测试模板。
当前作者检查命令见 [DSL_AUTHOR_TOOLS](DSL_AUTHOR_TOOLS.md)，不在 WSL 执行目标 ELF。

整轮前后 251 文件、298,570,112 字节校验一致，单项只校验声明依赖；电源均为
0x50000/current_flags=0。独立 WM 已回收，证据回读、核验后清理私有 RAM 副本。
正式桌面、原 Pi 项目/缓存/会话和 Windows 备份未修改；这不是实体屏视觉或 FPS 验收。
报告：/home/ss/build/prism/validation/dsl-host-frontend-542f2dc5f5bf2595-20261010T103849Z/REPORT.md。
冻结指纹 542f2dc5f5bf25953f2462319ad2f02de54ceb16c7b249964f325d22651aaabf；
文档收尾后另存非 Markdown 输入不变证明，后续部署需重新构建绑定完整源码指纹。

## 2026-10-10：D7b1 来源、预算与两阶段发布任务

WSL GCC14 ARM64 全量构建完成，246 个 ELF；最终专项 Pi 测试与 WSL 全量构建并行，
随后同一完整构建的相关原生 **62/62** 通过。预算准入后创建来源、候选/index 持有统计、
排队后的来源复核、发布输出/安装输入保活、取消/超预算/失败保留和混合来源已验证。
生产 Host 包元数据、Slot 与 Preview/Master 调度的迁移仍待 D7b2。

整轮前后 **81 文件、150,768,082 字节**全量校验一致，单项只校验声明依赖。
最终逐项 0x50000/current_flags=0；早期专项暂存读数 0x50005，按既有用户供电例外
授权继续并保留记录，全局默认门禁未改。仅清理已结束且完整归档的 D7a 私有 RAM 副本。
正式桌面、Pi 原项目/缓存、会话及 Windows 备份未修改。

报告：/home/ss/build/prism/validation/dsl-frontend-task-fdcb63f90afa9140-20261010T031759Z/REPORT.md。
冻结指纹 fdcb63f90afa9140d238a00e2245a79ce6090ddffd8cdd79fd79687c987cd9f3；
补记后 1153 个非 Markdown 输入逐项不变，后续部署需重建绑定完整源码指纹。
编译工作空间为显式准入估计，待后续实测校准；本轮不是 Host 切换、Wayland/GPU、视觉或 FPS 验收。

## 2026-10-10：D7a 统一前端编译候选

D6c 已提交为 `ba0830f`。D7a 在 WSL 全量 GCC14 ARM64 构建完成，记录 245 个 ELF；
专项 Pi 测试与全量构建并行，最终相关原生 **59/59** 通过。四类候选、Preview 独立闭包、
来源释放、内容锁、限额/取消与发布前来源变化已验证；Pi 实际实现摘要与 WSL 生成的
源码/构建设置清单一致。Host/包元数据与调度预算在 D7b 迁移。

整轮前后 **78 文件、147,161,370 字节**全量校验一致，单项只校验声明依赖。
逐项健康读数 0x50000/current_flags=0，保留用户供电例外授权及全局默认门禁。
仅清理已结束且完整归档的 D6c RAM 副本；正式桌面、Pi 原项目/缓存、会话和备份未改动。

报告：/home/ss/build/prism/validation/dsl-frontend-bfb94c98c3a959fe-20261010T011533Z/REPORT.md。
冻结指纹 bfb94c98c3a959fea5e801260da661de318bfc748f41a349bf21ddf419d76eae，
补记后 1146 个非 Markdown 输入逐项一致；后续部署须重建绑定完整源码指纹。
本轮为 CPU 编译/资源链验证，不代表生产入口切换、Wayland/GPU、视觉或动画 FPS 验收。

## 2026-10-10：D6c 只读资源包、内嵌来源与工具

D6a/b 已提交为 `bd4dbf6`；D6c 在 WSL GCC14 ARM64 全量交叉构建完成，
记录 244 个 ARM64 ELF。专项 Pi 测试与全量构建并行，最终使用同一完整构建执行
相关原生 **58/58** 通过。只读文件/内嵌来源、包内模块和图片导入、短 authority、
内容锁/来源释放、索引与 payload 损坏/越界/声明/限额/取消、文件变化及打包工具
已验证。本轮未打开 Wayland/render worker/GPU，不是视觉或动画 FPS 验收。

整轮前后 **77 文件、144,735,242 字节**全量校验一致，单项只校验声明依赖。
逐项健康读数 0x50000/current_flags=0，显式记录用户供电例外授权，保留默认门禁。
仅清理此前已结束且完整归档的 D6b 私有 RAM 副本；正式桌面、Pi 原项目/缓存、
会话与 Windows 备份未替换或删除。

报告：/home/ss/build/prism/validation/dsl-resource-pack-a890c9fdf0abbb05-20261010T000921Z/REPORT.md。
冻结指纹 a890c9fdf0abbb0500dbbedb96ecf83e31abf820749a3aef25cec392e40df1e1；
补记后 1140 个非 Markdown 输入逐项一致。后续部署需重建绑定完整源码指纹。
资源包格式/工具见 [DSL_RESOURCE_PACK](DSL_RESOURCE_PACK.md)，D7 正式入口统一待实现。

## 2026-10-10：D6b 类型化资源与图片 owner

WSL 全量交叉构建完成，242 个 ARM64 ELF；专项 Pi 测试与全量构建并行，
最终相关原生 **57/57** 通过。资源常量/组件参数、Prepared/组合身份、实际数据锁、
异步内存 PNG 解码和 SDK preload/staged install/失败保留/释放已验证。
本轮没有打开 Wayland/render worker/GPU，不是视觉或动画 FPS 通过。

75 个部署文件、141,778,674 字节在整轮前后全量校验一致，单项只校验声明依赖。
逐项读数 0x50000/current_flags=0，记录用户当前供电例外授权；早期暂存 0x50005
记录保留。仅清理本轮已结束且已归档 WSL 的旧 RAM 副本以释放验证空间。
正式桌面、原项目/缓存、会话和 Windows 备份未替换或删除。

报告：/home/ss/build/prism/validation/dsl-resource-binding-79c11b0cbcd0146b-20261009T161323Z/REPORT.md。
冻结指纹 79c11b0cbcd0146b716809b4f57b43ad9523ba17c3072ff03e7dcf8d194c9fa7；
补记后 1129 个非 Markdown 输入逐项一致。后续部署需重新构建绑定源码指纹。
D6c 资源包、内嵌来源与工具，以及 D7 正式入口迁移仍待实现。

## 2026-10-09：D6a 二进制来源与资源路由

D1–D5b 已提交为 `8f7d8d2`；其后的 D6a 改动在 WSL 全量交叉构建完成（240 ARM64 ELF），
新增 Pi 原生测试与 WSL 全量构建并行，随后相关原生 **53/53** 通过。
来源实例/内容隔离、二进制限额、mount 与相对路径、`res://` DSL 导入及锁校验已覆盖；
typed data import、图片 owner 与资源包仍待 D6b/c，不代表 GPU/视觉/动画 FPS 通过。

私有 RAM 部署的 71 文件、123,067,258 字节整轮前后全量校验一致，单项只检查声明依赖。
显式记录用户当前供电例外授权，暂存/逐项读数 0x50000，逐项 current_flags=[0]；全局默认
门禁保持。早期新增夹具未限定 String 导致语义绑定失败的原始轮已保留，修正夹具后通过。
正式桌面、Pi 原项目/构建缓存和 Windows 备份未替换或删除。

报告：`/home/ss/build/prism/validation/dsl-resource-f04fc7e02f06030f-20261009T133447Z/REPORT.md`。
冻结指纹 `f04fc7e02f06030f8e445361fdc176c1c072d72875d26dab6a0c9af6633a9f08`；验证后
仅补记 Markdown，1122 个非 Markdown 输入逐项一致。后续部署须重新绑定完整构建指纹。

This project was recovered on 2026-10-08 from Raspberry Pi storage with known byte corruption.
The verified GitHub master checkpoint is `6a6f1cee244aeda9280261120831726766541271`.
The local `codex/wsl-arm64` branch adds the WSL workflow and updates two stale test assertions
for `DslProperty::Last` from 57 to 59, matching the added tooltip properties.

## Environment

- Windows WSL2 distribution: `PrismDebian`, Debian 13 x86_64; Linux user `ss`.
- Source: `/home/ss/project/prism-workspace`; build: `/home/ss/build/prism/{dev,prod}`.
- Tooling: `/home/ss/opt/prism-wsl-tooling`; read its `README.md` before deployment.
- GCC 14 AArch64 cross compiler, baseline ARMv8-A / Cortex-A72. Never use `-march=native`.
- Target sysroot: `/home/ss/opt/prism-arm64-sysroot`, matching Pi Debian 13 ARM64.
- Primary Skia SDK: `/home/ss/opt/prism-skia-arm64-clean`, rebuilt in WSL from pinned official sources.
  The Pi-extracted bootstrap SDK remains preserved at `/home/ss/opt/prism-skia-arm64`.
- Pi: `ss@192.168.137.6`. WSL SSH uses a dedicated key and a Windows SSH transport bridge.

Build and source writes belong in the WSL Linux filesystem, not the Pi TF card or `/mnt/c`.
Host Wayland scanner runs on x86_64; compiled application/test binaries are ARM64 and must run on Pi.
Do not run CTest directly against ARM64 binaries on WSL or claim that emulation validates GPU behavior.

```sh
bash /home/ss/opt/prism-wsl-tooling/configure.sh dev
PRISM_BUILD_JOBS=4 bash /home/ss/opt/prism-wsl-tooling/build.sh dev
python3 tools/check-code-style.py
```

`dev` includes all test/probe targets; `prod` uses `BUILD_TESTING=OFF` in a separate build directory.
Use `configure.sh prod` and `build.sh prod` when preparing a production configuration.
Completed builds record the Git revision, source fingerprint, CMake cache and ELF hashes.
Commit source changes and rebuild before a commit-named deployment. Do not use a stale manifest.

## Concurrent WSL build and Pi validation

Run the two machines concurrently whenever the next work is independent: while Pi validates
deployed version N, develop and cross-build version N+1 in WSL. Do not wait for the entire Pi
round before starting the next WSL build.

- Finish and preserve N's standalone package, manifest and tooling snapshots before reusing its
  WSL build directory. Pi runs only that verified deployment, never a live WSL build directory.
- Bind every test result and visual review to its build commit, manifest and file hashes. Keep
  deployed binaries, resources and captured runner/probe scripts fixed throughout that round.
- Each WSL build still needs a stable source snapshot. If development must continue during a
  build, use a separate worktree and build directory; do not edit the running build's source.
- Package N+1 only after its build completes. Deploy and switch the Pi validation session after
  N's round closes and its final full verification and evidence archival finish. Visual review
  also finishes before replacing the version the user is reviewing.
- A failed round keeps its original package and evidence for diagnosis. Independent WSL work
  may continue, but a newer successful build cannot replace or erase that failure result.

Full checks remain at the start and end of each Pi round; per-case checks cover only the case's
declared dependencies. Parallel WSL compilation does not count as a Pi test or visual pass.

## Pi testing and debugging

The pre-migration baseline was **31/32**, with `theme_compiler_test` receiving **SIGILL**.
Native/GPU regression remains unfinished. Cross compilation is not a test pass.
There were recurring undervoltage events and filesystem corruption. Do not infer a specific hardware
root cause or clear the failure record just because a fresh binary links.

Inspect first. Do not run tests while current undervoltage/throttle/temperature flags are set.
Historical flags also block tests by default. Only after the human has corrected the power supply
and current status is stable may `--allow-historical-throttle` be used to acknowledge old events.
Elapsed time alone is not evidence that the power problem was corrected.

```sh
bash /home/ss/opt/prism-wsl-tooling/pi-test.sh
bash /home/ss/opt/prism-wsl-tooling/deploy.sh --mode dev \
  --test contracts_smoke --test animation_timeline_test --test theme_compiler_test
PRISM_COMMIT=$(git rev-parse HEAD)
bash /home/ss/opt/prism-wsl-tooling/pi-test.sh inspect --commit "$PRISM_COMMIT"
bash /home/ss/opt/prism-wsl-tooling/pi-test.sh test --commit "$PRISM_COMMIT" --name contracts_smoke
bash /home/ss/opt/prism-wsl-tooling/debug.sh --commit "$PRISM_COMMIT" --name theme_compiler_test
```

Deployments go to private tmpfs directories at `/dev/shm/prism-wsl-ss/prism-wsl-test-<full-commit>`.
They do not replace installed programs or start/stop the real compositor service.
SHA256, ARM64 ELF and direct shared-library availability are checked after transfer.
Deployments disappear at Pi reboot; source and build artifacts remain in WSL.
Tests have isolated HOME/XDG/cache/temp paths, bounded runtime/output, and disabled core dumps.
GDB captures SIGILL, backtraces, registers and nearby instructions. Its exit code alone is not a test pass.

Only explicitly packaged tests are available remotely. Tests requiring modules, resources, a compositor,
or fixtures need a corresponding staging plan; existing source paths on Pi may still be damaged/old.
The tools do not yet provide a complete native/GPU regression harness. Read the repository test docs
and extend fixture staging before claiming complete regression coverage.

### Relocatable theme and owner-task fixtures

`theme_compiler_test`, `motion_contract_test`, `client_owner_task_motion_test`,
`client_owner_task_presentation_test` and `client_owner_task_paint_test` use the test-only
`tests/fixtures/resource_root.hpp` helper. Resources resolve relative to `/proc/self/exe`:

```text
<build-or-deployment>/tests/<test-binary>
<build-or-deployment>/share/prism/{themes,motions,ui}/...
```

This matches `DefaultThemeRoot()` for these binaries and has no source-checkout fallback.
CMake already stages the authored packages into the build's `share/prism`. The external WSL
packager must copy installed `usr/share/prism/{themes,motions,ui}` into the test deployment's
`share/prism` before computing its manifest. Every copied fixture must participate in file-size
and SHA256 verification after transfer and before each test. Do not redirect these tests to the
old Pi project. The copies are private test-deployment data, not new production install rules.

The motion-package negative cases use `temp_directory_path()` so their writes honor the isolated
`TMPDIR`. This migration covers the five named tests; other tests and native/GPU probes still need
their own explicit fixture/module/argument staging. A successful fresh run of the theme test
records whether SIGILL reproduces; it does not identify the historical corruption's root cause
or replace the full 32-test and native/GPU gates.

The 2026-10-09 initial bounded run on `eab2147` passed 7/7 tests with post-run verification of 87
deployment files. Its WSL evidence is
`/home/ss/build/prism/validation/pi-native-20261009T013531Z/REPORT.md`; this is a unit/CPU subset,
not complete native compositor or GPU regression.

### Owner-task motion regression selection (32 tests)

`tests/suites/owner_task_motion.json` preserves the exact 7b2 selection: the original 27 tests
plus `scene_interaction_test`, `control_value_test`, `slider_test`, `scroll_view_test` and
`scene_gesture_test`. It is a related regression gate, not all 162 current CTest entries.
The list was recovered from the pre-migration session's original selection commands; do not
replace it with an arbitrary set of 32 or combine successful subsets from different rounds.

The three additional clients `client_confirmation_test`, `client_feedback_test` and
`client_owner_file_panel_test` now use the same executable-relative resource helper. Their
production provider code and test assertions are unchanged. Other repository tests outside this
selection may still need separate relocation work.

```sh
bash /home/ss/opt/prism-wsl-tooling/deploy.sh --mode dev \
  --suite tests/suites/owner_task_motion.json
# After deployment, run each selected name with pi-test.sh test and the build's full commit.
```

The WSL packager reads CTest command metadata with `--show-only=json-v1`; this lists commands
without executing ARM64 programs. Selected module arguments must be checksummed artifacts from
that completed build's `tests/` directory; resource arguments must map to staged themes, motions
or UI. The manifest binds their relative paths to each selected test. The Pi runner resolves
arguments under its private deployment and rejects overrides of bound arguments. Missing,
unsupported or unverified arguments fail staging/validation rather than using old Pi files.

Keep manifests, CTest metadata, exact commands, full output, exit/signal/timeout results, tooling
snapshots and post-run checks in WSL validation storage. If the full debug build exceeds available
RAM alongside previous temporary deployments, first archive and verify those deployments' logs
and manifests in WSL, verify their artifacts remain in WSL bundles, then explicitly reclaim only
those owned temporary RAM deployments. Preserve the original Pi project, recovery sessions,
installed desktop and Windows backups. Do not automatically remove deployments in the runner.

A successful 32-test round does not replace the pending real Wayland/GPU Provider14 and Notepad4
regressions. The historical SIGILL record remains useful even when the fresh build passes.

### Round verification and declared per-test dependencies

Use the external WSL suite runner for grouped validation:

```sh
bash /home/ss/opt/prism-wsl-tooling/pi-test.sh suite \
  --commit "$(git rev-parse HEAD)" --suite tests/suites/owner_task_motion.json \
  --output-dir /home/ss/build/prism/validation/<unique-round-directory>
```

A round verifies the entire deployment before execution and again at the end. It binds the
manifest SHA256, build commit and selected names to a private active-round record. Before each
case it verifies only the declared closure: the test ELF, module/file arguments, all files below
directory arguments and implicit authored resources. SHA256, size, path/ELF checks and direct
system-library availability remain active for that closure. System libraries are not copied or
individually SHA-pinned by this mechanism. Font dependencies continue to use the Pi system font.

`tests/suites/owner_task_motion_resources.json` declares the implicit resource roots for all
32 selected tests, including empty lists for tests without package resource reads. Module and
resource-directory arguments come from CTest metadata. Themes depend on the sibling motion
packages, so both roots must be declared. The packager expands these roots into the manifest's
`test_dependencies` and the runner recomputes the closure to reject missing/extra dependency
records. Unknown/legacy declarations fall back to full verification, never an empty dependency
set. Standalone test/debug commands outside a round retain full verification.

The current round's manifest must remain unchanged; closed/expired rounds and tests outside its
selection cannot use the partial check. The host attempts the final full verification even when
a case fails. Missing/failed final verification means the round failed. A changed unrelated file
may be detected when its owning case starts or by the final full verification; it is not guaranteed
to be detected by another case's smaller pre-check. No background hash scan overlaps execution.
The logs separate verification bytes/wall/CPU time from the actual test process wall/CPU time.

During the dependency audit, `theme_protocol_test` was found to retain `PRISM_SOURCE_THEMES`,
which could read the old Pi checkout despite the previous round's passing process exit. It now
uses the same executable-relative `tests::ResourceRoot()` as the other relocated tests. Preserve
the prior round's exit results, but do not treat that old case as evidence of complete resource
isolation. Rebuild and rerun this selection after fixing the path.

## Codex recovery

Main historical conversation: `01a0d876-1ed3-77f0-a9d5-7ee7e550b3b7`.
Session files and the consistent state/history database snapshots were copied to `/home/ss/.codex`.
The same Linux username and source path were retained. Corrupt historical JSON lines were preserved,
not silently deleted. Do not remove the original Pi data or Windows recovery archives.

```sh
cd /home/ss/project/prism-workspace
codex resume 01a0d876-1ed3-77f0-a9d5-7ee7e550b3b7
```

The local Codex launcher supplies a WSL loopback bridge to the existing Windows proxy when needed.
It does not modify the account credentials or system-wide proxy configuration.
Read these instructions and the tooling README after resuming; prior chat statements may refer to
Pi-native paths, stale build artifacts or unfinished tests.

### Isolated real Wayland/V3D Provider and Notepad gates

The two native harnesses now resolve themes from a staged `share/prism` resource root rather
than a source checkout. Their optional `--resources` argument overrides that root explicitly;
the C++ probe's resource argument names this root, not a repository. The default build layout
and the private deployment layout are identical. No old Pi source or build cache is consulted.

```sh
bash /home/ss/opt/prism-wsl-tooling/deploy.sh --mode dev --native-owner-tasks
bash /home/ss/opt/prism-wsl-tooling/pi-test.sh suite \
  --commit "$(git rev-parse HEAD)" --suite tests/suites/native_owner_tasks.json \
  --native-owner-tasks --output-dir /home/ss/build/prism/validation/<unique-native-round>
```

This explicit dev staging includes the completed build's compositor, both probe ELFs, the
Provider fixture DSO, the actual Notepad package, harness scripts and themes/motions/shared UI.
Probes remain outside installation rules and production packages. The native action requires
an active verification round and manifest-bound arguments and timeout (270 seconds Provider,
150 seconds Notepad); ordinary unit tests retain their 60-second maximum. Each gate verifies
only its declared dependency closure; the round verifies all deployment files before and after.

Each harness creates its own private Wayland socket, headless GLES compositor and test files,
selects the V3D render node, exercises virtual pointer/keyboard protocol input, records actual
worker adoption and pixel commits, and reclaims the compositor. Provider covers 14 scenarios;
Notepad covers 4 actual business/file/close flows. Exit status, scenario coverage, adopted
receipts and compositor reclamation must all pass. Archive the complete native JSON and logs
in WSL; successful cross compilation alone is not a result. These gates do not approve visual
appearance, all themes, touch input, animation FPS or the installed VNC session.

Native harness runtime directories must use a short private path inside the owned RAM root.
Putting the Wayland socket below a full commit/round/evidence path exceeds AF_UNIX path limits.
The native runner uses the same private tmpfs root for TMPDIR; each harness still creates its own
private temporary directory. Unit-test HOME/XDG/temp isolation remains unchanged.

The test deployment archive must also preserve installed directories, including empty application
`assets/` directories. Package validation canonicalizes that declared assets path even when an
application currently has no assets. A file-only archive loses this directory and prevents shell
startup. The external packager records directory paths, archives them explicitly, and the target
checks their existence and containment. Empty directories are runtime package structure, not tests.

### 2026-10-09 real Wayland/V3D recovery result

Commit `1228fc63dc8fe0c04cf6c809b57b997bbaf47b36` passed Provider14 and Notepad4 on the
actual Pi in one final round `20261009T024941Z-eab14efeae01`. Both native compositors report
`V3D 4.2.14.0`, with real protocol pointer/keyboard events, adopted input/presentation metadata,
Notepad business file IO and WM-close/feedback recovery. Full pre/post checks passed for all 105
files (516,894,361 payload bytes); per-gate SHA checks used the declared dependency closures.
Both native gate compositors were reclaimed. Native theme was Square Light, not all themes.

The probes recorded 328 opening and 160 closing adopted intermediate samples, with 20 complete
cycles across scenarios. These are adoption observations, not an FPS benchmark. Original failed
socket-path and incomplete-directory attempts remain archived; both gates were rerun after the
packaging fix. Production C++ was unchanged. The preceding related CPU/SDK gate remains its
separate successful 32/32 round; fresh success does not diagnose historical SIGILL/corruption.

Report and raw evidence: `/home/ss/build/prism/validation/pi-native18-20261009T023236Z/REPORT.md`.
Actual Notepad and shared file-panel screenshots were captured in Glass Dark and Square Light
from an independent bounded localhost 5901 preview. During the final Windows connection check,
Pi SSH/Ping stopped responding; a working Windows end-to-end connection and cleanup after that
disconnect are not confirmed. Original VNC 5900 and installed packages were not replaced.
The full 7b3 environment-change/damage/fallback matrix and user visual approval remain pending.


The user subsequently restored connectivity. Uptime confirmed a reboot, so the exact WSL-held
verified checkpoint archive was restored to a new private RAM deployment, with all 105 files
verified again. Current power flags were 0x50005; the user's earlier explicit instruction to
proceed was recorded with `deploy --acknowledge-current-power`. This exception permits only
RAM deployment, preserves memory/load checks, and cannot authorize the native/test/debug actions.
The completed 18 native scenarios belong to the earlier 0x0 round; they were not repeated under
these flags. Restoration does not promise that hardware or filesystem damage is impossible.

The new isolated localhost 5901 preview and Windows SSH tunnel are up; Windows returned the
RFB protocol banner and fresh Notepad/shared-file-panel screenshots and input checks succeeded.
The approximately one-hour preview remains distinct from the original 5900 desktop. User visual
approval and performance acceptance remain separate; see the report's recovery section for logs.

The user has now confirmed the restored Windows TigerVNC 5901 Notepad view and operations as
normal: shared file panel, fonts/spacing/buttons, Cancel, text input and reopening Save as.
This scoped visual/interaction review passed; full 7b3 matrix and performance acceptance remain.

### 2026-10-09 physical DRM preview for 7c1

The Pi now has an HDMI display. A private working-tree runtime snapshot from the completed WSL
7c1 build runs directly on seat0/tty8, using DRM/libinput and V3D 4.2.14.0. The physical output is
HDMI-A-1 at 1920x1080/60Hz; both WM and Notepad report the hardware renderer. This refresh mode
is not an animation FPS result. No new VNC preview or persistent installation was used.

The transient service is bounded to two hours; existing installed programs, the old project and
remote session are preserved. Runtime files live in private tmpfs, including short socket paths
and empty assets directories. Before/after startup checks passed for 76 files, 18,808,535 bytes.
Power was 0x50000 with current flags zero. Tint Dark exercises the existing default projective
recipe; Glass backdrop export still falls back immediately. The user chose to retain this version
as the next development baseline; no additional per-case visual or FPS result was supplied.

Evidence and explicit stop/VT restoration commands:
`/home/ss/build/prism/validation/physical-2fb9bf89ba34899a-20261009T041557Z/REPORT.md`.


### 2026-10-09 D5b typed preparation and owner model contracts

WSL GCC14 full build completed with 239 ARM64 ELF artifacts. The new target gate ran on the Pi
in parallel with that full build; the same frozen source then passed 52/52 relevant native CPU gates.
The private RAM payload verified 70 files / 120,571,474 bytes before and after the round, with only
case dependencies checked before each case. No installed desktop/service, original checkout, old
build cache or Windows backup was replaced. The user-authorized current-power acknowledgement is
recorded explicitly in the private runner, without changing global tool defaults; health samples are
retained. This is not full CTest, Wayland/V3D, visual or animation FPS acceptance.

Evidence: `/home/ss/build/prism/validation/dsl-preparation-b601b442c524bbda-20261009T130929Z/REPORT.md`.
Frozen source: `b601b442c524bbda12a7af51853349306aef10058e58d45da32aae4d5d90d510`.
Only Markdown evidence was added after acceptance; non-Markdown inputs were verified unchanged.
A later deployment needs a fresh build record including those documentation changes.

### 2026-10-10 D7b2a registered layout and published critical composition

WSL GCC14 full build completed with 247 ARM64 ELFs. Final focused Pi 4/4 ran in parallel
with the full build, followed by 63/63 related native CPU gates against the same frozen source.
Round pre/post verification matched all 82 files / 154,660,722 bytes; per-case checks used only
declared dependencies. Registered Slot/Layout, typed LoadPlan composition, static source/selector
identities, shared source and pack container changes, model constraints, inert animated placeholders,
cancellation, budget failures and complete lease release passed. All final case power samples were
0x50000 with current flags zero. Earlier failed focused attempts and an interrupted initial full
build are retained; one focused attempt recorded 0x50005 under the user's explicit RAM exception.

Only completed D7b1/D5b private RAM snapshots were removed after confirming complete WSL archives,
successful results, manifest identity and no live process references. Formal services, original Pi
checkout/cache/sessions and Windows backups remain untouched. Production Host/package migration,
independent Wayland/V3D/physical display and FPS acceptance are outside this gate.

Evidence: `/home/ss/build/prism/validation/dsl-frontend-composition-387350d18bcfc4db-20261010T042302Z/REPORT.md`.
Frozen source: `387350d18bcfc4dbd06751c668c7ae7476bd44c9d4424b636a67e426ffc626f6`.
Post-acceptance changes are Markdown only; the report records non-Markdown verification.
A future deployment must rebuild to bind the updated complete source fingerprint.


### D7b2b package frontend and production Host integration (2026-10-10)

GCC14 ARM64 full build produced 248 ELF artifacts. An immutable private RAM snapshot on the Pi
passed **74/74** related gates while WSL repeated the full build: 71 CPU/SDK tests and three
isolated hardware Wayland/V3D gates (18 async Host, 14 owner/provider, four real Notepad scenarios).
All private WMs were reclaimed. Package manifests, seven applications and the standalone starter
use the module frontend contract; production Host no longer selects an old parser on failure.

Round-before/after hashing matched 239 files / 253,614,998 bytes; each test checked only declared
inputs. Final power samples were 0x50000/current_flags=0. The user's explicit private RAM power
exception was retained without changing default tooling gates. Formal services, desktop, original
Pi checkout/cache/sessions and Windows backups were untouched. Completed private snapshots were
cleaned only after WSL archival and process/reference checks; two failed rounds were additionally
read back in full, verified against their manifests/results, and archived before RAM cleanup.
All failed build/test evidence remains available in WSL.

Native tests exposed and fixed required-model initialization at staged/synchronous Scene creation
and feedback replacement. Feedback adoption and countdown now obey the restoration input barrier;
unit coverage and native Notepad recovery verify that clicks are admitted after restoration.
This gate does not establish physical display appearance, animation FPS, startup speedup or RSS peak.
Theme/motion/shared panel author entrypoints and author tools remain D7c; physical display/cost D8.

Evidence: `/home/ss/build/prism/validation/dsl-host-frontend-72bd187f0a02b96a-20261010T071145Z/REPORT.md`.
Frozen source: `72bd187f0a02b96aa5c626343fc51a1c468d56ede47724ddea642f52053ec2c5`.
The report records the final full build, complete native artifacts and Markdown-only follow-up proof.
A future deployment must rebuild to bind the updated complete source fingerprint.
