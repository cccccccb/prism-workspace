# Host stencil 能力实现与 flush/submit 拆分

日期：2026-10-15。前置分析见 [Host Replay 回退归因](HOST_REPLAY_ANALYSIS.md)。

## 实现与基线

保留标签 `host-stencil-implementation-baseline-20261015`，指向 8048925；其生产代码为
f26e883。分两次提交实现，随后统一构建、原生验证：

- `319499f`：枚举满足 RGBA8/GLES3/window 要求的 EGL 配置，优先 stencil≥8，随后
  按 samples、depth、color、stencil、config ID 排序。避免 EGL 默认排序优先选中无
  stencil 的配置，减少不必要的采样/深度成本。没有 stencil≥8 时仍选择可用配置；
  属性查询失败跳过该项，没有可用项则按原生命周期清理失败状态。
- `10fd287`：覆盖候选顺序变化、采样/深度代价、无 stencil 回退、不可查询/空候选和
  失败后的资源清理；像素测试在 stencil 0/8 下分别运行相同的 1/2/3 buffer 修复序列，
  检查实际 framebuffer stencil/samples，保留原精确像素门槛。

渲染器仍读取实际 GL framebuffer 能力并传给 Skia；没有伪造 stencil，未修改修复区域、
抗锯齿契约、生产 flush/submit 顺序或 SDK。没有 Pi、应用、主题特例，也没有版本兼容层。
无 stencil 的原生设备矩阵尚未覆盖；目前由平台模拟测试及实际 stencil0 pbuffer 覆盖回退。

完整 GCC14 ARM64 构建记录为 10fd287，267 ELF；manifest SHA256：
`4e4ee854fd851991054a2a4cb7bd3acdca3b2693536055850b194e20f564b7d5`。
WM 与原基线逐字节一致，运行时继续映射系统外部 wlroots 0.18。

## 统一验证结果

- 相关原生回归 **65/65**，包含 EGL 生命周期、Host/事务、绘制、缓存及损伤门槛。
- **12 个物理会话**：生产 A/B/A/B 四轮；生产/GL 诊断/生产及新旧 hover 五轮；
  resolve 参数补充诊断三轮。载荷哈希、系统库映射、进程回收和 VT 恢复检查通过。
- 新版本真实 Wayland 像素对照两轮均 **103 场景/104 次读回**，每轮
  partial79/full14/empty11。保留 RGBA 最大差 1、透明区精确的原有规则。
- 新旧各两段持续鼠标移动：静态及伴随 18 次内容更新；共 **480 motion**，全部通过。
  这轮 hover 无输入链路计时，不据此声称端到端鼠标延迟或 p99 已改善。
- 两份诊断 trace 共 **157836 条记录**，零丢失；代码风格、diff 和完整产物核验通过。

Pi 仅运行有界私有 RAM 验证；正式桌面、系统依赖与 SDK 未替换。供电沿此前用户明确
授权记录边界状态；32个边界读数的current flags均为0，历史告警位仍在，不代表区间内
持续供电监测，也不据此宣布最终FPS验收。完整读数见FINAL_CHECK。

## 无插桩生产 A/B/A/B

负载为相同的 warm10 事务序列，固定 WM。单位 CPU 为 ms，耗时为 s。

| 指标 | 旧1 | 新1 | 旧2 | 新2 | 新旧均值变化 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Host 进程 CPU | 2046.94 | 1925.27 | 2055.48 | 1888.31 | **−7.04%** |
| UI 线程 CPU | 1310.67 | 1364.01 | 1322.08 | 1346.69 | **+2.96%** |
| 总耗时 | 5.203 | 5.078 | 5.212 | 5.039 | **−2.85%** |

四轮 root 绘制为49/50/50/50，child 均20；full repair 均0；修复面积约1065万像素，
没有通过减少应绘制内容取得收益。结论是渲染侧收益稳定复现，但 UI 并未改善；与更早
07e 的跨轮数据相比仍有未收回的进程 CPU 回退，不能宣布整个 Host 已定稿。

## flush/submit 的当前成本

诊断在仓库外源码镜像中进行。对照锁定 SDK 的 `GrDirectContext::flushAndSubmit`，
使用等价的 `flush(surface, kNoAccess, GrFlushInfo())`、`submit(kNo)` 分别计时；
GL resolver 包装24类调用。没有增加生产 glFinish、同步等待或 GPU 计时查询。

第一份 trace 的 warm10 有51次 root Render，实际目标均 stencil8/samples0：

| 阶段 | 线程 CPU ms | 墙钟 ms |
| --- | ---: | ---: |
| RasterReplay | 115.54 | 115.61 |
| Ganesh flush | **210.73** | **320.44** |
| Ganesh submit | **0.234** | **0.286** |
| 已包装的 GL 调用，包含在 flush 内 | 72.90 | 188.03 |
| flush 扣除这些 GL 子调用后的自身 CPU | **137.83** | — |

补充 trace 的50次 root 绘制复现：Replay115.87、flush211.07、submit0.214 ms CPU。
因此不应优先改 submit 或 WM/KMS 提交流程。flush 的剩余138ms包含 Ganesh 准备/
资源/批次工作、尚未包装的 GL 状态调用及诊断成本，**不能全称为纯 Skia 几何处理**。

第一份 trace 中 GL DrawArrays1500次/29.35ms CPU，Clear1098次/21.41ms，
BufferData151次/4.34ms，BufferSubData151次/3.25ms；BlitFramebuffer51次为
13.45ms CPU/99.63ms墙钟。该 root warm 区间没有记录到包装的 shader 编译/链接、
纹理上传、readback、glFinish 或显式 sync wait，不能推广到冷启动及其他路径。

诊断进程 CPU2153.56ms，比相邻无插桩生产均值1926.65ms约高11.8%；诊断只用于
归因，生产收益取前述独立 A/B/A/B。不能把当前 flush210ms 与旧诊断84ms直接相减，
当作无观察者影响的精确回退量。也没有测量纯 GPU 执行时长。

## 小范围 resolve 与重复 stencil 准备

第二份 trace 记录 clear mask、blit 全部源/目标坐标、mask/filter，以及内部
multisample storage 的 samples/format/尺寸。warm10 的结果：

| GL 工作 | 次数 | CPU ms | 墙钟 ms |
| --- | ---: | ---: | ---: |
| 清 stencil（GL_STENCIL_BUFFER_BIT） | **1060** | 19.54 | 41.13 |
| 清 color | 50 | 2.49 | 12.08 |
| blit 111×54 →111×54 | 20 | 4.74 | 15.76 |
| blit 26×38 →26×38 | 20 | 6.25 | **77.45** |
| blit 107×54 →107×54 | 10 | 2.22 | 2.23 |

全部 blit 为原点开始的同尺寸 color/nearest；总计197420像素，**不是全屏复制**。
26×38 单次最长20.13ms墙钟，面积不能解释这一时长。墙钟与线程 CPU 的差值可能包括
驱动等待和线程被调度出去，尚不能将差值等同 GPU fence 等待。

完整 trace 捕获的内部缓冲为4 samples、GL_R8/GL_STENCIL_INDEX8配对，尺寸
32×64、128×64、32×16；窗口自身仍 samples0。锁定 SDK 的 AtlasPathRenderer 会
使用内部多重采样的 alpha atlas；这些记录与小路径遮罩及 resolve 相符。尚未捕获
Skia 内部任务身份和驱动调用栈，不能据此断言每个 blit 的路径所有者，也没有证明
这些 blit 在旧基线中完全不存在。该证据修正了“可能是窗口全屏 MSAA resolve”的猜测。

## 后续实施方案与验收门槛

1. **先减少无关绘制及重复状态准备。** 当前局部 repair 仍遍历整个命令流，50帧
   有8160条命令发令、1060次 stencil clear。利用已有 ink/scope 元数据，为不可变帧
   构造保守的受损内容索引；不相交的完整子树整体跳过，跨越 transform/clip/opacity
   的作用域保持配对。未知/无界效果保守保留，精确 repair region 不变。先量化哪些
   命令/clip 触发清除，避免把所有 stencil clear 都当成可删除的冗余。
2. **让命令展开与元数据随帧准备一次。** 两份 trace 为每root Render约5次展开，
   累计31.5–33.0ms CPU；ReplayValidate/OpacityHints 的部分成本与此嵌套，不可相加。
   PreparedFrame 统一持有展开视图、作用域和透明层边界，按不可变内容与资源身份失效；
   提交路径消费已准备结果，删除重复展开实现，不增加旧接口兼容分支。
3. **继续拆小路径 resolve 的依赖与 flush 剩余成本。** 给 Skia render task/atlas
   prepare、发令和 resolve 建立关联，补驱动等待或调度证据；确认重复路径是否可以按
   内容/变换/clip/资源身份缓存。可在外置实验中用 SDK 公开的
   `fInternalMultisampleCount=0` 做因果对照，但它可能改换抗锯齿/软件路径，必须同时
   检查像素、CPU回退、上传及总耗时；不能直接作为生产默认，更不能按Pi型号硬编码。

统一验收继续使用 stencil0/8、1/2/3 buffer、原生真实age、透明层/阴影/轮廓/变换、
resize与失败清理测试，再运行无插桩A/B/A/B及持续motion+事务更新。除总CPU与耗时，
还对照命令数、stencil clear、blit次数/面积及长尾，禁止靠扩大repair或放宽像素规则取巧。

已知的区域准备复制保留节点、最终验证/layout/commit/free仍同步，以及ShowFeedback
长事务问题依然存在。本轮修正了一个后端能力选择缺口，没有解决这些Host架构工作；
它们仍需独立按有界准备/提交/回收方案处理。

## 证据与恢复

本轮根目录：`/home/ss/build/prism/validation/host-stencil-implementation-20261015`。

- `FINAL_CHECK.json`、`BUILD_CHECK.json`、`analysis.json`、三个`ROUND_CHECK.json`。
- 根目录、`diagnostics/`、`resolve-detail/`各自保留payload/captured归档、manifest及原日志。
- `tooling/`保留源码镜像、GL调用计时、编译/链接输入哈希；`resolve-detail/`保存参数
  计时镜像及`storage-details.json`，`flush-source-evidence.json`固定相关SDK源码哈希。
- 首次诊断准备遇到缩进锚点不匹配；该初步构建未上Pi，原日志及镜像保留在preliminary
  项下，修正锚点后重建。生产构建和本轮目标测试未出现失败。
- 为RAM容量，逐文件验证WSL归档和目标副本，并检查无进程引用后，仅回收指定的已结束
  私有测试载荷；记录为`reclaim-old-*.log`。原始trace、失败证据与历史归档均保留。
