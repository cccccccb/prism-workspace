# Host 第一轮架构改造与 Pi 验证

日期：2026-10-15。前序依据：[分段计时与架构判断](HOST_ARCHITECTURE_TIMING.md)。

本轮减少了输入路径中的重复准备，生产 warm10 两次对照的平均 UI 线程 CPU 降低
33.1%，客户端进程 CPU 降低28.9%，耗时降低11.3%。这不是整套架构优化完成的声明：
同步区域事务仍有38ms阻塞，root绘制/修复量上升，GPU与帧节奏需要继续拆分。

## 保存的基线与提交

- `host-implementation-baseline-20261015` 指向 `ad7b16c`；改造前生产构建是 `291557f`。
  保留完整构建清单、旧静态链接工作负载、旧trace与WM定稿输入。
- P1 `134aac8`：普通交互按绘制机会准备帧，输入确认与完整帧构建解耦。
- P2 `a03f2ed`：反馈布局准备与最终绘制验证分开，区域拓扑校验不再复制两份整树Blueprint。
- P3 `9ac2ac2`：子窗口复用绘制内容缓存，内容校验和资源收集共用一次展开。
- `07e9103`：保留动画启停期间的一次性准备许可，先确认有序输入，再处理同批绘制机会。

全部实现提交后统一验证。生产最终构建 `07e910365856c76582467486a94041a6e76e03ad`，
GCC14 ARM64全量267 ELF逐项哈希通过；对照负载源码哈希相同，去调试信息后的
ELF已核对所有allocated sections一致。WM二进制与原基线相同，运行时仍使用Pi系统
`/usr/lib/aarch64-linux-gnu/libwlroots-0.18.so`。没有改正式桌面、系统库或电源策略。

## 实际落地的职责边界

### P1：一次性准备请求

UI先处理有序事件；发生场景变化时发送`PrepareFrameCommand`，然后确认输入序列。
render线程收到请求即清除root/child旧候选的绘制资格，保留已提交像素和输入基线。
因此不能把“输入确认到达”误当成“旧候选可以绘制”。

没有未确认输入、待处理命令或root/child回调阻塞时，render线程请求一次准备机会。
UI合并当前状态，构建完整packet，并用带UI load、worker、configure、opportunity id的
回答解除准备屏障。停动画不能撤销这次准备；新UI安装、过期configure和错误回答仍被校验。
输入命中继续使用已提交的InputSnapshot，没有提前改用尚未提交的live几何。

这是现有回调许可下的合并，不是固定60Hz限频。无像素变化且无待完成回调时，后续输入
仍可能立即触发一次新准备；不能据此宣称所有无效候选已经消失。

### P2：去掉重复绘制与拓扑复制，尚未完成有界提交

`PrepareDetachedLayout`只用于候选的绑定投影、布局和文本调整；它不授权安装。
最终`Mount/ReplaceRegions`仍执行完整绘制、输入/效果、保留属性和基础revision校验。
新增测试证明：布局阶段可以通过的非法glyph，在最终提交仍被拒绝，live状态保持原样。

删除原来的Blueprint对Blueprint递归比较，改为直接比较live/candidate结构与region更新。
仍检查未知、重复、重叠区域、mounted状态、契约、contour、transition、gesture等结构属性；
不通过删校验换性能。首次构造候选所需的ReplacementBlueprint仍存在。

**原方案中的“不可变准备结果 + 分预算/worker准备 + 有界原子提交”尚未完成。**
全候选构造、保留属性校验仍同步执行；不能把本次去重称为完整的异步事务架构。

### P3：持久绘制memo与一次展开

子窗口准备复用同Scene、native token、active node、kind与configure身份下的
PaintBuilderState；每个primitive继续比较实际bounds、contour、visuals和font。
局部控件/布局投影不会推进Scene revision，因此没有仅凭该revision复用旧RenderNode。
旧内容作为不可变引用存在，当前memo按节点/范围预算修剪，Scene只持有一个最近准备结果；
身份变化后建立新memo，不建立跨窗口或按应用名称的全局缓存。

PaintContent发布时，数值校验与资源收集共享同一个有界PaintCommandView。
外部内容图的身份、循环、深度、scope、数量及资源generation校验没有被跳过。
本轮未实现完整RenderTree复用、跨消费者派生摘要缓存或增量共享SceneSnapshot。

审计`prism/runtime`、`prism/host`、`prism/contracts`和`prism/render_skia`，未发现按Pi、
应用ID或主题ID选择性能快路的逻辑。`app_host.cpp`的`"glass"`是默认主题选择，保留；
它不是主题专用优化。测试负载中的Notepad/SquareLight属于固定对照条件。

## 统一验证

- 代码风格、800行门槛、diff检查通过；未加入Qt、版本升级或旧协议兼容分支。
- Pi相关回归60/60通过，覆盖Scene/输入快照/动画/区域事务、反馈与任务面板、
  child surface、绘制图、渲染协议和生命周期。不是整个仓库所有CTest的重跑。
- `paint_graph_render_test`和`paint_layer_cache_test`明确记录V3D 4.2.14.0，
  像素对照、缓存关闭/冷/热、资源失效、repair与context清理通过。
- 4轮无观察器生产对照 + 4轮补充物理会话通过；受控真实DRM/V3D、固定WM和相同Notepad负载。
  成功hover三轮各2×120事件，共720次；2份新trace共80836条记录，零丢弃/时钟错误。
- 首次补充会话因验证脚本缺少`PRISM_HOST_HOVER_REPORT`失败。日志、归档及正常回收证据保留，
  修复脚本并建立新载荷后重跑；不把该失败计入8轮通过记录。
- 每轮核对载荷、系统依赖、真实wlroots映射、进程回收及seat/VT恢复。

仍有current power flags 0/5交替，按此前授权进行有限RAM测试。以下是这台Pi在本轮条件下
的结果，不外推健康供电、x86/其他ARM、Glass全桌面、稳定60FPS或USB到光子延迟。

## 生产 A/B/A/B 对照

warm10为10次真实任务面板开合及反馈；两个版本使用同源工作负载，不启用分段观察器。

| 指标 | 旧A1 | 新B1 | 旧A2 | 新B2 |
| --- | ---: | ---: | ---: | ---: |
| 耗时 s | 5.794 | 5.032 | 5.891 | 5.328 |
| Host UI线程 CPU ms | 2192.758 | 1426.548 | 2206.570 | 1518.360 |
| 客户端进程 CPU ms | 2655.106 | 1837.143 | 2667.062 | 1946.999 |
| WM CPU ms | 470 | 370 | 480 | 400 |
| root Scene构建次数 | 121 | 55 | 120 | 52 |
| root实际绘制次数 | 41 | 55 | 40 | 51 |
| child像素提交次数 | 20 | 20 | 20 | 20 |
| root修复像素量，百万 | 69.815 | 85.142 | 68.112 | 85.140 |

两次均值：UI CPU −33.1%，进程CPU −28.9%，耗时 −11.3%，Scene构建 −55.6%。
UI CPU是进程CPU的一部分，不能相加。WM代码不变，WM CPU下降是工作负载变化的结果。

**GPU侧有代价**：root实际绘制增加，修复像素均值约增加23.5%，而内容损伤总量仍约
51.12百万像素。新版50次full repair；旧版40/41次。不能用CPU下降声称GPU也变快。
输出present次数还受整段时长与WM调度影响，不作为应用FPS。

## 分段归因与输入

新warm诊断与前轮同种观察器的旧warm比较：

| 指标 | 旧诊断 | 新诊断 |
| --- | ---: | ---: |
| 每次反馈candidate完整Build | 2 | 1 |
| 完整646槽位快照次数 | 200 | 131 |
| PaintCommandView展开次数 | 约45300 | 9662 |
| CommitRegions self CPU，10次 ms | 175–178 | 93.169 |
| 子窗口Prepare次数 | 60 | 31 |
| ShowFeedback最长 wall ms | 60.359 / 76.308 | 38.000 |
| CommitRegions最长 wall ms | 见前轮trace | 17.847 |

新ShowFeedback仍10/10次超过16.67ms；构造候选10次CPU66.224ms、完整快照CPU222.043ms、
内容展开CPU251.277ms。新warm输入排队最大3.311ms，但这轮事件抵达时点不同，**不证明**
38ms同步事务期间到达的任意输入也能及时处理；UI仍会被该事务阻塞。

持续hover诊断（旧trace来自前轮；不是同一时刻的配对统计；每段120个虚拟motion）：

| 指标 | 旧纯hover | 新纯hover | 旧hover+内容更新 | 新hover+内容更新 |
| --- | ---: | ---: | ---: | ---: |
| 完整packet/Scene构建 | 140 | 93 | 118 | 81 |
| 用于root Render的候选 | 29 | 39 | 14 | 34 |
| Host Pump CPU ms | 857.768 | 552.255 | 877.482 | 621.434 |
| motion排队 p99 ms | 6.559 | 6.216 | 17.296 | 7.917 |
| motion排队最大 ms | 6.988 | 6.281 | 19.012 | 9.413 |

两次诊断内容更新均18次；本轮无观察器旧hover实际更新17次，新版18次，因此不拿这两段
冒充严格同更新次数的延迟对照。motion排队起点为render线程入队入口，终点为UI handler入口，
不是硬件输入或屏幕呈现延迟。队尾motion合并仍有效；trace零丢失与事件合并是两件事。

纯hover尾延迟只小幅变化；叠加内容更新时改善较明显。新版仍有93/81个候选只产生39/34次
root Render，部分工作仍未转化为像素提交。RootRender wall最大54.090/27.333ms，
不是纯GPU计时，可能包括CPU、驱动/同步等待；仍不满足全路径稳定16.67ms的证明要求。

## 下一步实施与验收方向

1. **先补root提交与损伤时间线。** 按frame/输入序列关联准备、实际提交和presentation，
   同时记录buffer age、unknown age、content/repair面积、force/resize及parent-clean原因。
   先解释新增约10次full repair，区分必要父子表面屏障、hover重新命中和可合并中间状态。
   用异步GPU timer/fence归因GL执行与CPU等待，不通过glFinish制造新的同步瓶颈。
   验收不只看总CPU，还要看每任务GPU工作、最后状态与呈现延迟。
2. **继续完成P2事务架构。** 对region结构建立可复用的不可变准备输入；将候选构造、
   binding投影和最终测量分预算推进，或交给独立shaper的准备worker。准备结果显式携带
   topology/base revision、viewport、theme、binding和resource依赖。UI提交阶段只做
   有界冲突检查/替换；过期准备取消或重建。不能把live Scene交给worker，也不能把鼠标
   hover等变化全部粗暴纳入同一重试revision，导致持续输入下永远提交不了。
   必须同步修改Host“请求接受/准备完成/失败”语义及所有调用方，删除替代后的同步路径。
   新增持续输入期间反复打开反馈、主题/resize/资源变化、取消与连续事务测试，测最长连续UI占用。
3. **再压缩快照与重复内容工作。** 先缩小到受影响region/祖先和实际native subtree，
   再引入不可变节点共享；校验/资源摘要绑定受信发布身份与代次，外部输入仍完整校验。
   补100/1000/8000节点规模、长期开关面板、字体/图片代次及缓存峰值内存测试。
4. 固定已保存基线重复同负载A/B/A；之后覆盖Glass完整桌面、x86及另一ARM盒子。
   所有策略依据协议、依赖和能力，不按应用名、主题名或Pi型号分支。

本轮支持继续优化Host内部准备/提交边界，没有证据要求推翻WM/Host分离或独立dialog设计。
但同步整树事务、重复快照和GPU修复放大尚未解决，不能将当前实现作为性能最终定稿。

## 证据

`/home/ss/build/prism/validation/host-implementation-20261015`：

- `BUILD_CHECK.json`、`prism-build.json`、`build-final.log`、`style.log`；
- `production-summary.json`、`ROUND_CHECK.json`、`captured.tar.gz`及60项原始日志；
- `diagnostics-final/ROUND_CHECK.json`、`summary.json`、`flow.json`与原始trace；
- `warm-timing-summary.json`、`critical-path.json`、源码镜像、编译/链接输入哈希；
- `diagnostics/`保存失败的脚本会话；不覆盖失败证据。
