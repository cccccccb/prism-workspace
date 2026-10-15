# Host 性能分析起点（2026-10-15）

后续计时已完成，当前结论与方案见[Host架构计时](HOST_ARCHITECTURE_TIMING.md)。
下文保留为本轮测量前的假设与基线，不替代后续实测。

## 固定条件与证据边界

WM 使用恢复外部 wlroots 的 `291557f`，保留二维直接呈现、逻辑 Capture、离屏
allocator/存储池、硬件光标输出复用与既有局部材质优化。Pi 只是验证设备，不以修改
Pi 电源策略、系统库或特定应用分支作为通用优化。Host 优化前固定 WM、主题、应用、
字体、分辨率与渲染后端；保留未插桩生产对照，诊断构建另存仓库外。

本轮没有改 Host 生产实现。下面区分源码确认的工作量、历史测量与待验证假设；不把
旧测量百分比当作新基线占比，也不把 CPU 总量差直接解释为端到端关键路径。

## 当前生产测量

外部依赖验收证据：`/home/ss/build/prism/validation/wm-external-baseline-20261015`。
17项功能/GPU测试、6个物理会话、2160输入均通过；固定Host/apps仅替换WM。

| warm10 | 旧WM前 | 当前WM | 旧WM后 |
| --- | ---: | ---: | ---: |
| 总 elapsed 秒 | 5.887 | 5.847 | 5.804 |
| WM 进程 CPU ms | 500 | 480 | 440 |
| Host Pump owner线程 CPU ms | 2433.827 | 2205.765 | 2194.712 |

当前WM会话的客户端进程 CPU 为2656.882ms，Pump占约83.0%。其余约451.117ms包含
其他线程及Pump范围外工作，不能直接称为渲染CPU。Host代码未变，前后数值也会波动，
不能把本轮2205.765ms相对前组的下降归为Host优化。该结果支持先拆owner线程的工作量，
尚不证明用户可见延迟主要由哪一段造成。供电端点仍5→0，不作健康功耗/帧率承诺。

## 线程与计时边界

`AppHost::Pump` 调用 `ClientApplication::Pump`，后者在 owner/UI 线程处理渲染事件、
输入、动画状态与 `PublishFramePacket`。`PumpProcessingTimer` 的 CPU 来源是
`CLOCK_THREAD_CPUTIME_ID`，仅覆盖该线程 Pump 范围，不包含渲染线程、后台任务及
Pump 外工作。它的 processing wall 是总 wall 减已记录 poll，仍可能包含其他等待。

FramePacket 经 render_commands 队列交给 `ClientRenderOwner::DrainCommands`，然后
`PrepareSubmit` 做损伤比较、buffer-age repair、Render，`CommitPixels` 做 EGL Swap。
root 与 popup 有独立提交路径。提交、frame callback、presentation、UI 对输入几何的
采用不是同一事件；输入可先到达渲染线程，等待 UI 消费及状态确认后才改变可见内容。

因此至少分开记录：owner thread CPU、render thread CPU、进程 CPU、两线程 wall、
队列等待、frame-opportunity 等待、EGL/驱动等待、WM 接收/呈现。跨线程时间不直接相加，
同线程嵌套 span 同时给 inclusive 与 self；Render/Swap wall 不命名为纯 GPU 时间。

## 优先调查项与可实施方向

| 优先级 | 已确认的代码路径 | 下一步证据 | 有条件的优化方向 |
| --- | --- | --- | --- |
| H1 | `Scene::ValidateCandidate` 会强制 Layout/Paint 并 Build；历史关闭反馈路径出现两次 candidate 验证 | 以事务 ID 关联 PrepareDetached、CommitRegions、ValidateCandidate，记录输入代次、节点数、self CPU 与重复次数 | 同一输入下转移已验证的准备结果；绑定、主题、viewport、资源或拓扑变化即重新验证，保留事务失败回滚 |
| H2 | `CaptureResolvedSnapshot` 遍历全 nodes，复制 style/text/children 等；`Scene::Build` 在原生 popup 场景还复制 snapshot | 分开记录快照、轮廓、文本、RenderTree、DisplayList、popup plan 的 CPU、节点数、复制/分配次数 | 根据实际失效原因复用不可变内容和几何结果；优先减少重复准备，再考虑有预算的增量快照 |
| H3 | `SamePaintCommands` 构造两个展开视图；`CollectImageUses` 再构造一次，渲染端还做损伤比较 | 记录每 packet 展开次数/命令数、相等比例、图片代次变化、CPU；识别是否真的重复消费同一不可变内容 | 将可复用的派生索引附着于不可变内容，保留资源 generation/epoch 检查；不能仅凭指针或 scene revision 推断像素相同 |
| H4 | Publish 有 revision 早退，但 Capture 在 popup fallback 后允许第二次 Build；UI Pump 前后都尝试发布 | 记录早退/实际 capture/二次 build/队列替换/被消费/提交数量，关联迟到输入 | 若未消费 packet 大量被覆盖，按帧机会合并昂贵准备；不延后业务输入处理、不破坏最终帧与 submitted input 屏障 |
| H5 | root/popup 各自 Render/Swap；repair 可能大于 content damage | 记录两 surface 的 damage、buffer age、绘制量、GPU作业与等待、输入到提交时间线 | 根据证据优化损伤或重复渲染；保持独立 popup 生命周期、callback 与资源所有权 |

H1–H3 是调查顺序，不是已经证明的当前收益排名。`Scene::Build` 已有无 Layout/Paint
早退、Layout 条件执行、RenderTree 前态复用；`PublishFramePacket` 已有 revision 早退，
不能将所有调用次数当作全量构建次数，也不应无证据加另一个全局缓存。

## 可复核的历史线索

`/home/ss/build/prism/validation/wm-surface-breakdown-20261014/REPORT.md` 第4节的
诊断 warm10：DisplayList self CPU 1005.971ms，CaptureResolvedSnapshot 744.119ms，
Layout 主计算 277.821ms。10个临时 candidate 各 Build 两次，candidate 共345.918ms；
30个 Composite-only packet 中20次子 plan 准备用374.286ms。这说明先查准备工作有依据，
但该轮 WM 与时序不同，不将18.8%/13.9%等比例沿用到当前版本。

## 下一轮计时与判定方案

1. 固定当前 WM 与系统 wlroots，先跑未插桩 Host 的 cold、warm10、idle、live 更新、
   hover/控件跨越、弹窗开合；Square 隔离客户端，再用 Glass 验证交互影响。
2. 仓库外诊断仅修改 Host 链路，给上述 H1–H5 添加有界二进制 span，记录 monotonic、
   thread CPU、线程、frame sequence、事务/资源代次、dirty 原因及计数；不输出用户文本。
   计时不得同步刷盘，记录容量、丢失与测量扰动，生产→诊断→生产夹测。
3. 关联输入收到→UI消费→FramePacket发布→render取出→root/popup提交→呈现。
   区分输入队列积压、CPU准备、渲染、协议等待；WM 内部整数 age 不能替代此链路。
4. 只对同一场景/同一时间窗计算 p50/p95/p99、最长连续阻塞、每帧 CPU、分配/复制量。
   空闲 CPU、功能/像素/输入几何一致性共同作为门槛；不以 burst 平均帧数冒充稳定FPS。
5. 形成带当前 self CPU 占比和失效条件的实施清单后再修改 Host；逐阶段提交，完成一组
   后统一验证。保留 WM 基线用于归因，x86/其他 ARM 需各自验证后才能声称跨设备收益。
