# Host 候选布局复用与快照直接构造

## 本轮结果

2026-10-16，保存 `host-layout-reuse-baseline-20261016`（46d6036，生产fd0cf9f），
一次完成两项修改、分别提交，再统一交叉构建和Pi验证：

- `b9f8db0`：Snapshot槽位直接构造，删除整槽位默认构造之后的临时节点构造、移动赋值；
  children按已知数量预留空间。空槽仍具有原索引、零generation和不可见状态。
- `39dedfe`：候选校验保留准备阶段已完成的布局，取消无条件Layout失效。仍强制生成
  新绘制命令，完整验证命令、形状、布局指标、效果和输入区域，不以已测量代替可提交。

生产A/B/A/B中UI线程CPU均值 **−4.43%**、进程CPU **−2.57%**。本轮负载获得小幅收益，
不是Host性能定稿。所有修改依据框架状态与数据依赖，无Pi、应用名或主题特例。
WM保持既有外部wlroots基线，未替换正式桌面或系统库。

## 失效与行为边界

绑定、viewport变化继续使用已有失效机制。提交时从live同步的popup token/anchor、滚动
偏移、图片ready和intrinsic size如有变化，保守标记Layout/Paint及输入几何失效。
图片完成不一定增加事务revision，不能只依靠准备时的revision拒绝或复用候选。

新增测试验证未变候选提交不重复整形、提交时绑定变化重新整形，以及准备后图片尺寸变化
在下一次live Build之前已得到正确提交几何。既有无效glyph/度量、回滚、稀疏NodeId、
主题变化、源Scene销毁、过期事务和原生child测试继续通过。

这轮没有改变ShowOwnerFeedback的同步成功含义，也没有把借用live Node的准备对象
交给后台线程。异步事务状态机、预算化回收、不可变节点共享尚未实施，不能把这两项
局部优化称为上一轮三项架构工作的完成。

## 统一验证

- GCC14 ARM64完整构建 **267 ELF**，全部哈希/CMakeCache校验通过；WM字节不变。
- Pi相关原生测试 **69/69**，共 **9个物理会话**。
- 两轮真实Wayland像素对照各 **103场景/104读回**，partial79/full14/empty11；
  维持原RGBA及透明像素判定，stencil0/8、1/2/3 buffer门禁通过。
- 旧/新hover各静态和18次内容更新，共 **480 motion**通过。
- trace **134699条，零丢失**；载荷、系统库映射、进程及seat/VT恢复通过。
- 24个供电边界读数current flags全部0；沿既有有限私有RAM测试授权执行。
- 代码风格和diff检查通过；本轮构建及目标测试无失败。

生产构建：`39dedfed5d17e684ffed03a3d5bee844a71449fd`。
manifest SHA256：`7464a81640bce632bf192f9837d3c001e8e1e777842f27c6675359cb202b3c28`。

warm-ten-cycles按旧/新/旧/新顺序，各十周期：

| 指标 | 旧均值 | 新均值 | 变化 |
| --- | ---: | ---: | ---: |
| UI线程CPU ms | 1265.74 | 1209.69 | −4.43% |
| 进程CPU ms | 1688.73 | 1645.37 | −2.57% |
| 段耗时 s | 5.0685 | 5.0129 | −1.10% |
| root绘制次数（两轮） | 55 / 55 | 60 / 58 | 动画采样不同 |
| 峰值RSS KiB | 115018 | 114996 | −22，视为无明显变化 |

旧进程CPU1690.26/1687.20ms，新1654.26/1636.47ms；旧UI1271.01/1260.47ms，
新1220.15/1199.23ms。每轮child像素提交20、live layout60、state commit20、Full repair0。
新root绘制略多，repair像素仅小幅变化；不把root绘制数当稳定FPS。
峰值RSS由wait4读取，包含冷启动。上述小样本结果不代表所有场景或其他平台性能。
hover结果验证输入流程，发送端lateness不是Host处理延迟；没有测量USB到光子延迟。

## 阶段计时与剩余瓶颈

31份仓库外镜像、35个编译单元插桩；生产源码和安装包无探针。当前生产夹持两轮进程CPU
1677.63/1655.34ms，诊断1854.07ms，观察开销 **11.26%**；root分别56/59及50帧。
上一轮观察开销约14%，因此跨轮阶段时间只辅助定位，不直接当生产提速百分比。

十次反馈的Layout计算从上一轮 **30次降为20次**，与新增计数整形测试相符。
Snapshot全warm累计由132次/233.96ms变为131次/158.87ms；直接构造把节点默认构造
移入填充阶段，因此应比较完整Snapshot，不能单独用Initialize下降比例宣称收益。
本轮Initialize9.02ms、Populate147.55ms、Scroll0.26ms，仍有整树字段填充开销。

本轮十次反馈累计CPU：

| 阶段 | CPU ms | 最大墙钟 ms |
| --- | ---: | ---: |
| ShowFeedback | 363.50 | 36.72 |
| RegionAdvance | 89.23 | 8.99 |
| 其中6130次保留节点克隆 | 61.57 | 单节点0.33 |
| 其中交互准备 | 9.46 | 0.99 |
| ValidateCandidate | 95.68 | 9.65 |
| CommitValues | 14.21 | 1.49 |
| 同步CommitRetire | 41.36 | 4.22 |

子阶段包含于父阶段，不能相加。36.72ms是有观察器的同步反馈最大值，不能用它与
上一轮76.52ms直接宣称长尾减半，也不能当输入延迟。高频内容发布仍170.94ms累计CPU，
含验证、资源收集及展开；其中独占83.55ms仍混合分配/比较/释放，尚不能据此删除验证。

## 后续实施顺序

1. **先减少保留描述复制，而非继续优化替换Blueprint。** 将不随运行状态变化的bindings、
   transitions、原始state rules、property contract、component来源等收敛为不可变描述；
   候选共享描述，保留properties、resolved state、layout、editor、presentation为各自状态。
   先逐字段审计写入者，不能把会被主题/绑定修改的值直接共享。维持Node地址与NodeId身份，
   以主题、绑定、交互、替换和失败回滚测试验证候选隔离。目标是减少6130次深复制与相应释放。
2. **明确反馈接收和提交结果，完整迁移消费者。** 引入带请求身份的pending/ready/
   committed/failed/cancelled结果；Host、SDK、业务结果路径和测试同步迁移，不加旧兼容层。
   UI pump推进准备，取消/新请求/owner关闭后不得发布旧候选。移除辅助方法隐式Complete；
   预算覆盖交互准备、布局、验证和索引，不能只给克隆循环加截止时间。单次整树调用仍超预算
   时必须继续拆算法，不能把一次大调用包装成一个“预算步骤”。
3. **沿所有权边界回收。** 对41.36ms组合阶段进一步区分节点、索引和render memo，
   明确纯CPU对象与线程绑定对象。以owner线程预算队列分步拆树作为默认方案，队列同时限制
   待回收节点/字节，积压时限制新事务接收或合并可替代请求；关闭时可靠排空。
   析构不再占同次提交调用才算移出关键路径，不能只把unique_ptr移动到函数末尾。

这三项应组成下一轮完整架构修改及统一验证。最终发布检查仍需覆盖Scene/request、
配置、主题/资源身份；原生child接管和root clean屏障继续成立。GPU flush/驱动等待是
独立的剩余问题，本轮未改变MSAA、KMS或设备电源策略。Host仍未达到优化上限。

## 证据与保留

`/home/ss/build/prism/validation/host-layout-reuse-20261016`：BUILD_CHECK、FINAL_CHECK、
analysis、phase-analysis、transaction-analysis和detail-analysis；production/diagnostics
各自保留载荷、归档、ROUND_CHECK、原始日志及trace，tooling保存镜像和编译输入哈希。

本轮WSL检查：dev约19GiB、上一轮证据675MiB、可用约898GiB，无其他活动构建；
相关目录均受保护，没有删除WSL或Pi历史产物。文档提交后生产源码不变，当前构建仍绑定
上述生产提交；正式部署需以当时完整源码指纹重新构建。
