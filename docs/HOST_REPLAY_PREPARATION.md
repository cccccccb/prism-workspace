# Host 局部重放与共享准备：实现及统一验证

## 结论与基线

2026-10-16 完成两项通用修复，统一交叉构建和 Pi 验证通过。单帧渲染工作量下降，
但生产 A/B/A/B 的进程 CPU 均值仅下降 **1.17%**，UI CPU 增加 **4.31%**。
当前可作为正确性验收后的开发基线，不能宣称显著的整体性能提升、帧率提升或输入
端到端延迟改善。旧性能基线继续保留；WM、外部 wlroots 和正式桌面部署未变。

- 修改前：`host-replay-preparation-baseline-20261016` → `f7eb071`。
- `f771df3`：局部 repair 跳过不相交命令和完整配对作用域。
- `efadfdb`：不可变绘制内容共享验证、展开和重放准备。
- GCC14 ARM64 完整267 ELF；manifest SHA256：
  `accc8d7f8a5f6c2106a917c333c4dc7d97e21bcc6989aec030d6fd6d64140082`。

## 实现范围与约束

`PlanPaintReplay` 为展开命令建立区间及保守设备空间 ink 边界。只跳过与所有精确
repair 矩形均不相交的命令或完整 transform/clip/opacity 作用域，同时推进透明层索引。
边界沿用既有几何规则并增加2设备像素保护；未知边界、不可逆变换保守执行，clip不缩小
用于剔除的ink。Full重画不剔除，保留独立完整像素参照。没有扩大repair或放宽像素规则。

`PreparedPaint` 统一持有展开视图、数值/作用域及资源验证、透明层提示和重放区间。
上传准备、透明层缓存与Replay消费同一结果。所有资源仍验证，包括repair之外的命令。
原生root/child提交使用持有不可变DisplayList的RenderFrame；每target按内容身份与资源
epoch复用准备，资源变化或target重建使其失效。同步借用内容的调用每次重新准备。

这只是**渲染端共享准备**：上游DisplayList构建、SamePaintCommands、CollectImages和
CompareDamage仍会独立展开。FramePacket不持有GPU对象；没有按应用、主题或Pi写死策略，
没有新增版本号或历史兼容层。计时镜像和运行探针保存在仓库外，不安装进生产包。

## 统一验证

- clang-format19与代码风格检查通过（636生产文件、266测试文件，最大生产文件694行）。
- 完整267 ELF及CMakeCache/manifest哈希复核通过；WM与旧基线字节相同。
- Pi相关原生测试 **67/67**，包含stencil0/8、1/2/3 buffer、缓存、变换、透明层，
  新增配对作用域剔除、Full旁路、资源验证、不可变准备复用及资源epoch失效检查。
- **12个物理会话**：生产A/B/A/B四轮；细化计时及hover五轮；轻量时间线三轮。
- 新生产两轮真实Wayland像素校验各 **103场景/104读回**，partial79/full14/empty11；
  RGBA最大误差1与透明像素规则不变。
- 新旧hover各覆盖静态和18次事务更新，合计 **480 motion**；本轮未测得完整输入到显示延迟。
- 两份trace共 **78448条**、零丢失；各轮载荷、系统库映射、进程清理及seat/VT恢复检查通过。

Pi重启后私有RAM根目录不存在，首次stage在运行测试之前拒绝；保留失败日志，确认缺失
后仅重建用户私有0700目录并使用同一冻结载荷恢复。首份诊断镜像的旧函数锚点也在上Pi
前修正，原失败日志保留。无生产构建或目标测试失败。供电沿既有有限RAM测试授权记录；
32个边界读数的current power flags均为0，详见FINAL_CHECK。未清理Pi旧文件；WSL当前构建和最新证据受保护，本轮未删除
可恢复性不明的产物。

## 无细化插桩的生产对照

相同warm-ten-cycles，旧/新/旧/新顺序，各运行十次周期。CPU为整个段的累计线程或进程
CPU，不是单帧值；两样本均值不能提供统计显著性保证。

| 指标 | 旧均值 | 新均值 | 变化 |
| --- | ---: | ---: | ---: |
| 进程CPU ms | 1901.78 | 1879.56 | −1.17% |
| UI线程CPU ms | 1349.66 | 1407.82 | +4.31% |
| 段耗时 s | 5.1077 | 5.0966 | −0.22% |
| root绘制次数（两次运行） | 50 / 50 | 55 / 56 | 增加5 / 6帧 |

child像素提交均20，layout均60，state commit均20；没有Full repair。
新增repair面积分别1700/2040像素，恰为每新增帧340像素。不能将UI增加归因为单一函数，
也不能用单帧加速掩盖帧数量变化。

## Replay、flush与submit拆分

下表是上轮细化trace与本轮细化trace各50次root绘制的累计值，**不是无插桩性能A/B**。
本轮把准备移出了Replay，因此必须合并Prepare和Replay再比较。

| 指标 | 上轮 | 本轮 |
| --- | ---: | ---: |
| root命令展开次数 | 250 | 50 |
| root展开CPU ms | 32.96 | 8.21 |
| 准备加Replay CPU ms | 115.87 | 72.99（14.89+58.10） |
| 绘制命令发令 | 8160 | 3770 |
| stencil clear次数 | 1060 | 670 |
| Ganesh flush CPU / 墙钟 ms | 211.07 / 337.20 | 173.06 / 292.20 |
| submit CPU ms | 0.21 | 0.26 |
| root Render CPU / 墙钟 ms | 338.68 / 464.87 | 250.64 / 369.70 |

本轮跳过1110个区间、4390条命令。准备14.89ms内包含展开8.21ms、验证0.83ms、
透明层提示0.15ms、区间计划4.76ms，不能再与准备总数相加。

blit仍50次，面积降到32980像素；25×40二十次、13×16二十次、21×42十次。
其中13×16累计CPU6.81ms、墙钟99.70ms，最大单次14.40ms；flush剩余自身CPU约109.50ms，
包含尚未包裹的GL工作。面积不足以解释墙钟长尾，但墙钟减CPU不等于纯GPU等待。
尚未关联Skia任务身份、驱动栈或调度等待，不能据此关闭MSAA、修改KMS或加入Pi专用策略。

## 额外小帧的轻量时间线

细化计时只观察到50帧，会改变帧合并时机。补充只保留发布、采样、损伤和提交边界的
轻量计时；同一新生产的前/后对照绘制59/52帧，轻量版本53帧。计时版本进程CPU1910.44ms，
两侧生产1894.07/1882.19ms；仍有观察开销和运行波动，不可当作严格零开销对照。

53帧中有3次content/repair均340像素，全部沿
`FrameOpportunity → PublishPacket → CapturePacket → RootDamage`产生。
对应frame46/59/78，上一提交45/58/77；前一帧content340但因age历史需repair224084。
这3帧采样前后pixels revision各增加2、transaction revision不变，准备墙钟分别
11.40/11.63/13.23ms，Capture占10.86/11.09/12.68ms；均在wm-opening测试阶段。

结合HandleFrameOpportunity中的AdvanceAnimations路径，证据指向动画采样产生的新像素
内容，而不是单纯重交同一缓冲。尚未定位到具体节点或动效，不能直接删除这些帧，也不能
断言这是WM合成变慢。真正的问题是**很小的内容变化仍支付较重的Host准备成本**。

## 下一轮明确实施范围

1. **共享上游不可变内容分析，减少重复展开。** 本轮warm全局9348次展开，独占CPU
   226.57ms，渲染端仅其中50次/8.21ms。DisplayList构建主要调用链分别2070次/56.21ms、
   child准备2860次/23.07ms、候选验证3400次/14.49ms；root CompareDamage链300次/45.65ms。
   优先让稳定不可变子树持有命令视图、资源引用和保守边界，构建、收集资源、损伤比较消费
   同一分析结果。SamePaintCommands增加严格内容身份/结构复用快路，保留必要语义比较，
   不用指针不同直接判内容不同；资源epoch、变换及生命周期必须正确失效。
2. **把小动画更新与整帧复制分离，推进有界事务准备。** Snapshot130次独占CPU229.48ms，
   PrepareChildValues独占101.56ms；ShowFeedback十次累计包含子调用333.68ms、最长34.72ms。
   先给340像素变化关联实际dirty节点、动画与root/child快照份额，再让不可变未变子树共享，
   仅准备变化部分；提交前校验最新身份，提交/回收保持有界。保留动画终态、输入确认及
   child接管/root clean屏障，不靠延时丢帧来降低数字。Inclusive与exclusive不能混加。
3. **拆flush剩余CPU及小路径resolve等待。** 外置诊断关联Skia atlas/task、发令和resolve，
   同时采样线程调度/驱动调用栈。确认可重复路径的内容、变换、clip和资源身份后再决定缓存。
   抗锯齿策略实验必须伴随像素、CPU回退、上传、总CPU和帧数对照；不作为设备特例默认值。

下一轮仍分commit实现后统一验证；同时记录帧数、每帧准备成本、全段CPU、输入长尾及
原生像素，避免只看Replay或只看repair面积。现阶段更明显的架构压力在Host上游准备与
同步事务，尚无证据表明WM已到硬件极限。

## 原始证据

目录：`/home/ss/build/prism/validation/host-replay-preparation-20261016`。

`BUILD_CHECK.json`、`FINAL_CHECK.json`、`analysis.json`、`detail-analysis.json`、
`expansion-callers.json`；根目录、`diagnostics/`、`timeline/`各自保留载荷、归档、
ROUND_CHECK和原日志。`timeline/tiny-frames.json`给出小帧到发布链的对应；
`tooling/`和`timeline/build-record.json`记录外置镜像、编译输入及二进制哈希。
