# Host 节点描述共享与统一验证

## 结论与提交

2026-10-16，保存 `host-node-descriptors-baseline-20261016`（5960d72，生产39dedfe）。
两项实现分别提交，全部完成后统一构建及Pi验证：

- `1be655d`：分离不可变NodeDescriptor。bindings、transitions、原始state rules、
  allowed properties、property/model contracts、component trace和origin由候选共享。
- `874e9d9`：已解析state rules采用只读共享存储；每个节点的state_values、交互状态、
  布局、presentation及属性仍独立，主题切换生成新解析结果并在提交时交换。

原生行为与像素检查通过。生产进程CPU均值−0.83%、UI CPU−0.44%，区间重叠且绘制次数
不同，**未建立明显整体性能收益**。保留39dedfe作为前一性能基线；本轮保留经过验证的
共享结构，为后续减少候选复制提供明确所有权边界，不将结构改善等同于已达到硬件瓶颈。

## 所有权审计

NodeDescriptor只在MakeShallowNode内有可写构造引用，Node存储shared_ptr<const …>，
返回构造节点后无可写别名。CopyRegionNode仍复制可变NodeValues，但只增加描述和已解析
规则的引用计数；候选销毁不再销毁这些共享内容，最后一个所有者退出时正常释放。

不能把名字像“描述”的所有字段一起共享：gesture可以通过SetGesture改变，theme_refs
会被直接属性或交互修改移除，因此仍属于各节点独立状态。resolved state rules只在构造
时解析，ApplyTheme通过新候选重新解析，CommitValues交换解析结果；state_values保持
可变且独立，动画、hover和focus不会写入共享规则。没有引入历史兼容层、版本变化或
按Pi、应用、主题选择的分支。

新增用例在PrepareRegions后修改调用者Blueprint，验证冻结的binding名称和属性不受影响，
候选投影不提前影响live，提交后绑定仍正确。既有主题/状态、动画、gesture、契约、来源、
过期、回滚、生命周期和原生child门禁继续覆盖共享后的边界。

## 完整验证范围

- GCC14 ARM64完整 **267 ELF**及哈希核验通过，WM字节和外部wlroots基线保持。
- Pi相关原生 **69/69**；**9个物理会话**，进程回收及seat/VT恢复通过。
- 两轮真实Wayland像素对照各 **103场景/104读回**，partial79/full14/empty11，
  原RGBA/透明像素判定及stencil0/8、1/2/3 buffer门禁保持。
- 旧/新各两段hover共 **480 motion**完整；静态更新0，动态更新旧19、新18。
- 分段trace **134315条，零丢失**；完整载荷和实际系统库映射核验通过。
- 代码风格/diff检查通过；生产构建及目标测试没有失败。

最终汇总脚本首次失败：历史脚本硬编码动态hover恰好18次更新，而probe本来按50ms
间隔更新直到120-event发送线程完成，明确要求至少5次。旧版此次为19次，新版18次。
修正汇总检查为已有契约（静态0、动态至少5、各120输入），记录准确更新次数，保留原始
失败日志。没有修改probe或重跑以挑选结果，也不把这些不同更新次数当作等负载延迟对照。
生产warm-ten-cycles依然严格十周期，与这个汇总断言无关。

生产提交：`874e9d99777e53b1c3552c965264e6f8bb22379a`。
manifest SHA256：`d2b3fee01e8423151e175524a496946720ffbbe8eed6640d3f1996a424ac7e88`。

## 生产对照及内存

旧/新/旧/新四轮，每轮warm十周期：

| 指标 | 旧均值 | 新均值 | 变化 |
| --- | ---: | ---: | ---: |
| UI线程CPU ms | 1207.87 | 1202.53 | −0.44% |
| 进程CPU ms | 1646.06 | 1632.42 | −0.83% |
| 段耗时 s | 4.9525 | 5.0426 | +1.82% |
| root绘制次数（两轮） | 59 / 59 | 58 / 56 | 不同动画采样 |
| 峰值RSS KiB | 114662 | 114574 | −88，未建立内存收益 |

旧进程CPU1653.41/1638.72ms，新1649.66/1615.18ms；旧UI1209.32/1206.42ms，
新1214.28/1190.78ms。每轮child像素提交20、live layout60、state commit20、Full repair0。
新root少画1/3帧，因此不能把均值下降全部归因于共享。新旧CPU区间也有重叠。

冷功能周期（应用已启动，并非进程启动基准）：旧进程CPU203.26ms，新205.59ms（+1.15%）；
UI96.96→97.84ms（+0.91%），段耗时+4.91%。未建立冷阶段改善或稳定回退。首次构造
确实多一个描述分配，有状态规则时还有共享规则存储；收益主要面向后续候选复制/释放。
RSS由wait4在退出后读取，覆盖冷/warm过程；不以88KiB差异宣称内存优化。

## 剩余CPU成本

仓库外31份镜像/35个编译单元计时，生产代码和包无探针。当前生产夹持进程CPU
1667.84/1617.20ms，诊断1864.05ms，观察开销 **13.49%**；root60/55及50帧。
上一轮观察开销11.26%，所以跨轮分段值不能当精确生产提速或严格因果分解。

十次反馈累计线程CPU，旧为上一轮布局复用诊断：

| 阶段 | 旧 ms | 新 ms |
| --- | ---: | ---: |
| ShowFeedback | 363.50 | 357.42 |
| RegionAdvance | 89.23 | 85.61 |
| 其中6130次保留节点克隆 | 61.57 | 56.88 |
| 其中交互树准备 | 9.46 | 10.82 |
| ValidateCandidate | 95.68 | 95.65 |
| CommitValues | 14.21 | 14.06 |
| 同步CommitRetire | 41.36 | 36.40 |

克隆/回收的观察值下降与减少深复制的设计一致，但绝对节省有限，不能重复相加父子阶段。
最慢同步反馈仍36.22ms墙钟/36.12ms线程CPU，其中RegionAdvance8.48ms、
CommitRegions15.77ms、PublishPacket3.96ms。整体同步长事务尚未消除。

全warm Snapshot130次/162.78ms CPU、Layout70次/82.84ms、ContentPublish16550次/
169.15ms；这些计数仍说明整树准备工作存在。GaneshFlush70次/207.69ms CPU、
306.53ms墙钟，Submit仅0.29ms CPU。不能把flush全部解释为GPU饱和，也不能把墙钟减CPU
直接解释为GPU执行：它可能包含同步、调度或驱动等待，需要进一步关联。

## 下一轮应改变的重点

继续拆几个小字段难以解决长事务。建议把下一轮作为完整事务架构迁移，顺序为：

1. 明确反馈请求身份和接收/完成结果，统一Host、SDK及业务消费者；pending/ready/
   committed/failed/cancelled有明确终态，新请求、owner关闭、主题/配置变化取消过期候选。
   同步bool成功不能偷偷改成“入队成功”，不加旧兼容层或内部版本。
2. 移除辅助方法的隐式Complete，把准备、交互解析、布局、校验、索引构造拆成可推进工作；
   保留发布前的最终身份检查和原子提交。不能仅给Clone循环设预算，然后一次性做整树校验。
   先以owner线程推进，现有live Node借用不能直接交给任意工作线程。
3. 拆分旧节点/索引/render memo回收，以节点/字节上限控制积压；只在证实无线程归属后
   才可转移纯CPU释放。否则owner线程分步回收，关闭可靠排空，过载时控制新事务接收。
   把析构移到同一次UI调用末尾不算解决问题。

同时用参数化负载区分节点总量、变化节点数、损伤面积和输入频率，验证局部变化不再
随整树规模线性增长；记录所有线程CPU、输入排队分位数、吞吐、峰值内存、取消/积压情况。
迁移工作线程只降低UI占用而总CPU或队列持续增长，不算达到目标。

“接近硬件瓶颈”需要在相同视觉质量下证明：没有明显重复准备/复制、UI长任务受控、队列
有界，剩余限制可通过CPU采样、驱动/提交/fence关联和GPU计时定位到必要计算、带宽或
执行/呈现能力。不能仅靠单机FPS、一次flush长等待或一次CPU下降判定。本轮仍有明确软件
与架构瓶颈；没有完成硬件输入到光子延迟、稳定FPS或x86/其他ARM物理性能验收。

## 证据与环境维护

`/home/ss/build/prism/validation/host-node-descriptors-20261016`保存完整构建清单、
FINAL_CHECK、生产/阶段/lifecycle分析、两组ROUND_CHECK、原始载荷/日志/trace，以及
`initial-final_check.log`、`initial-diagnostic-check.log`和`aggregation-fix.txt`。

WSL可用约897GiB，当前dev、最新基线和历史证据受保护，本轮未删除WSL历史副本。
Pi起初仅剩94MiB；得到用户明确批准后，对两份旧生产载荷核验WSL归档、Pi manifest及
逐文件哈希，并用root检查进程cwd/exe/fd/maps无占用，才删除它们的bin/share/tests。
释放699785216字节；原日志、manifest、最新Pi基线及全部WSL证据保留。清理路径、脚本及
结果见pi-reclaim-candidates.json、reclaim_pi.py、pi-reclaim.log。没有扩展到其他Pi目录。

正式桌面、系统库和电源策略未替换。文档提交后生产源码不变，当前构建绑定上述生产提交。
