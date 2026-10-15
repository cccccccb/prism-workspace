# 通用绘制内容复用：成本归因与 B 方案

日期：2026-10-13。源码检查点 `29fd20238f30acbae7c5e728a1adcac92a2541ae`。
状态：**B1/B2 与 B3 首轮严格策略已实现，并通过各自专项门槛**。
客户端透视/缩放 RasterPolicy 首版暂缓；窗口级运动转向
[WM surface 呈现](WM_SURFACE_PRESENTATION.md)。独立 opaque 优化仍待后续确认；真实 Notepad 严格策略0命中，
不声明其翻起性能改善。B3 结果与独立成本见第11.5节。
当前仍是单一开发契约，不增加 SDK、DSL、模块、协议或包版本，不加历史兼容路径。

## 1. 本次解决的问题

A 已缩小任务面板的透明组离屏边界。剩余成本分为客户端 owner 的重复光栅化与
WM 的输出合成。两部分分别观察、分别优化，不能把它们合成一个由 WM 识别 DSL
节点的缓存，也不能把整个 owner 冻结后阻止真实内容和输入更新。

第2、3、9节保留实施前的测量记录：该诊断没有修改生产 C/C++、主题、业务应用、
安装包或正式会话，观察器在仓库外重新编译。第10节记录本次 B1/B2 生产实现。

## 2. 已确认的客户端变化

最终 Scene/既有 RenderTree 与帧快照使用相同 owner、UI generation、frame sequence。
已完整覆盖 warm 第1次打开/关闭及第2次打开；后续缺失的场景记录不参与内容稳定性结论。
记录按实际字段重建，不能把 source revision 或 render generation 的改变当成像素变化。

- 主 owner 分支有203节点。完整范围内实际绘制变化集中于悬停视觉与状态文字。
  局部模态切换同时改变大量节点的 interaction.enabled；多数没有对应视觉改变。
- 同在 owner 呈现组内的34节点临时区域会改变可见性、布局与后代身份。
  因而整个 owner 并不稳定，缓存必须按实际变化失效。
- 工具栏113节点、文档区57节点在包含所有内部 presentation 的逐值比较中保持稳定；
  前者仅14节点可见、10 glyph，后者仅3节点可见且文档为空、0 glyph。逻辑矩形面积
  分别68,112与1,782,264像素，不能把矩形面积或节点数当成实际GPU绘制复杂度。
  这份样本不能证明重文档文字的缓存收益。节点数量和分析中的
  NodeId 只描述这份样本，**不能成为生产缓存规则或 renderer 分支条件**。
- 新旧 source revision/render generation 不相等时，实际视觉可能仍相等。
  例如一帧194个 RenderNode 变化中只有2项实际内容变化，另外192项只是元数据。
  另一帧180项变化中只有1项实际内容变化。

三个完整 warm 段共24个packet、20个任务绘制builder帧；同帧既有树与builder输入一致。
其中21对相邻场景的整个owner实际绘制值及内部呈现比较，13对未变、8对改变。这是
内容稳定性统计，不是缓存命中率；变化时仍须重绘，外部透视栅格环境也尚未获得复用资格。

稳定候选仍需覆盖内部呈现、clip、子内容顺序、字体/图片、主题、scale、输出环境和
context 生命周期；当前样本相等不等于永远可复用。输入快照与任务采用必须继续独立更新。

### 2.1 观察器的界限

v1 内容记录因逐标量保守计数而过早触及容量，实际应用基线缺失，不能用于内容结论。
v2 增加最终只读 Scene/RenderTree 采样，已有记录重建无矛盾，但整体仍到达64MiB
typed payload 上限：92个 packet 中69个有完整最终场景记录，45个事件未保存。
这是**诊断完整性失败**；不把整轮诊断称为通过，也不补写或推断缺失帧。

完整的三个 warm 段可单独用于逐值归因。该只读采样 CPU P50约12.63ms、P95约15.26ms，
明显扰动 UI 调度；本轮不用于宣称生产 FPS 或 B 的性能收益。源场景 getter 不重新做
文字 caret/selection 后处理；实际绘制的 caret/selection 以既有 RenderTree visuals 为准。
关闭时原始 BuildOwnerTaskFrame 结果还会经 ComposeTaskPaint 追加已保留面板；最终
packet 命令才是提交内容，不能把这一步误认为树或身份不一致。

## 3. 已确认的 WM 合成

v2 的14个严格 warm Intermediate 帧，通过客户端最后完成 fence 的真实依赖关联到
唯一 WM render job，再关联到唯一 scene commit 和实际 wlroots pass。32帧 v1 数据
单独保留，不能因其 WM 观察完整而修饰 v1 的客户端诊断失败。

| v2 观察项 | 结果 |
| --- | --- |
| 输出 / repair / new damage | 1920×1080；14帧均整屏2,073,600像素 |
| 每帧 scene 绘制 | 一次整屏不透明底色 + 一次整屏客户端纹理 |
| 实际 GLES 混合 | 底色绘制关闭混合；客户端纹理开启混合 |
| 客户端 opaque region | 空；scene buffer 未判为 opaque |
| 绘制纹理与 surface 关联 | 14/14通过实际 client-buffer texture 身份唯一关联 |
| opening WM run→done P50 / scene CPU P50 | 6.288ms / 0.658ms，11帧 |
| closing WM run→done P50 / scene CPU P50 | 6.442ms / 0.695ms，3帧 |
| capture / blur / material 成功 pass 增量 | 本次 Square 样本均为0 |

公共 pass 的 blend_mode 只是请求值，底色即使请求 premultiplied，后端也会因 alpha=1
关闭混合。本轮通过实际 glEnable/glDisable 与 glDrawArrays 的转发记录确认绘制时
状态，没有 glGet、GPU query 或读回。裁剪面积是请求的光栅覆盖面积，包含重复覆盖；
不等于显存流量或硬件忙时。run→done 包含调度/IRQ/完成通知，也不是纯 GPU 时间。

本轮客户端串行完成跨度 P50约13.72/13.90ms，加唯一依赖 WM 约20.04/20.35ms。
这些有观察器的数据说明两个成本通道仍在；不证明一个通道的优化能消掉另一个。

## 4. B 的抽象：内容、呈现实例和帧

| 对象 | 职责 | 失效或变化 |
| --- | --- | --- |
| PaintContent | 稳定数字身份、内容 revision、局部 ink、不可变命令/有序子内容引用、资源依赖闭包 | 实际绘制值、内部几何/clip/呈现、子内容或资源改变 |
| PaintInstance | 内容引用、整个内容单元的外部 transform/opacity/clip、组合位置 | 单元整体运动或放置变化 |
| PaintFrame | 本次有序组合、环境与采用身份、必要资源强引用 | 本次快照生成与采用 |

### 4.1 身份和内容 revision

- 内容身份属于 producer 的数字命名空间，不使用应用名、控件名、DSL 字符串、
  owner/panel角色、FBO/BO地址或图形资源编号。
- UI generation、frame sequence、任务 cycle/projection 继续承担原有生命周期职责；
  它们不直接充当每帧失效的绘制内容 revision。
- revision 反映实际绘制 payload。输入 enabled、source revision 或重建计数改变，
  但绘制值未变时，不必生成新的绘制内容。
- 父内容必须覆盖有序子内容、身份及 revision；不能只比较 children IDs。
- 内部 transform、opacity、clip 仍属于内容。只能把一个明确绘制单元的整体呈现
  移到 instance；不能从命令中删除所有变换和透明度再计算“内容哈希”。
- 生产身份采用有所有者和溢出检查的 revision/依赖协议；本轮诊断 FNV64 哈希不是
  生产正确性的唯一依据。相等性与失效规则需有明确可检查的数据基础。

### 4.2 顺序与粒度

按通用隔离/绘制依赖语义选择单元，保留背景、子内容、边框和内外阴影原有顺序。
缓存选择只能改变计算方式，不能改变共同 opacity 的重叠语义、裁剪、投影或输入采用。

父内容改变时，可以继续引用未变的子内容；子内容不应因父 instance 在运动就被复制
展开或更换身份。第一阶段不把所有节点纹理化，不引入分块缓存或节点增量布局。
GPU 单元的选择需评估额外 pass、像素面积和在途显存，不能仅凭“有一棵稳定子树”
就断言增加一张纹理会更快。动态子内容必须正常刷新或使其所属内容失效。

## 5. 层间边界

```text
注册式 DSL 属性 / 业务状态
             ↓
 Scene → 不可变 PaintContent + PaintInstance → PaintFrame
             ↓
      render worker / Skia
             ↓
 Wayland buffer + damage + opaque metadata + fence
             ↓
 WM surface 可见性 / 合成 / 输出呈现
```

- DSL/Runtime 负责 typed 语义、内容身份与不可变快照。UI 不持有 SkImage、SkSurface
  或 FBO；业务任务继续负责输入、取消、采用、退役和资源生命期。
- Renderer 只读通用绘制内容和能力/预算，不读取业务类型、应用名、任务角色或 WM
  窗口内部数据。GPU 对象由拥有 context 的渲染线程独占。
- Wayland 适配器提交实际 surface 像素与 metadata，不向 WM 发送内部缓存命中或节点ID。
- WM 只处理 surface/buffer、geometry、stacking、damage、opaque、同步和输出。
  客户端像素在动画中改变，WM 仍需合成；producer→WM fence 不能删除。

## 6. GPU 复用的资格、质量和预算

内容 key 的依赖至少覆盖实际内容 revision、字体/图片版本、raster 环境、scale、
色彩空间、context lifetime 和明确的 RasterPolicy。UI ImageVersion 与 Skia
ResourceTable generation 是不同命名域，分别验证，不能直接数值比较。

不透明度及满足像素相位条件的设备整数平移可以先按严格策略处理。当前动画包含
缩放/透视：原实现在最终 CTM 栅格化文字，缓存局部像素再投影会改变 hinting、AA、
阴影和采样。它需要明确的密度、最大放大、终态重光栅、采样与质量回退规则，不能
默认逐像素等价。质量参考必须独立于性能对照。

backdrop 依赖下方场景；仅本内容命令稳定不足以复用。未知依赖、非法/极端投影和
无法证明的边界继续沿 A 的保守处理，不用缓存绕开安全约束。缓存保留完整所需 ink，
不能只保留上次外部 clip 可见部分。

条目数、单层尺寸、GPU 实际字节与在途资源有界；context丢失、UI/资源退役、主题/
scale/configure 改变须失效。淘汰和销毁在正确线程/context执行；不支持、预算不足
或构建失败时沿相同通用接口直绘。缓存命中不代表帧已呈现或输入已获授权。

## 7. 独立候选：可证明的 opaque metadata

本次 Square Light 最终命令以根 clip 和整屏 alpha=255 的 FillRect 开始，位于
owner 呈现组之前。它是通用覆盖分析的候选证据；当前生产并未提交 opaque region。

建议独立设计“最终绘制的保守不透明覆盖”通道：producer/renderer 通过通用绘制
语义证明覆盖，FramePacket 携带 typed 区域，Wayland 适配器在匹配的 buffer commit
提交。resize、scale、失败/被跳过帧和 metadata 代数必须匹配。WM 继续使用标准区域
做遮挡与混合选择，不识别 Prism 主题名，也不重新分析客户端 DSL。

没有证明就提交空区域。不能把透明背景、圆角、阴影和投影的透明边缘声明 opaque，
也不能因窗口矩形或主题名看似不透明就填满区域。包含透明边缘的窗口仍可提交独立
证明的不透明内部区域；资格由实际绘制证明决定，不按 Glass/Square 等主题名判断。优化是否节省底色绘制和混合成本，
仍需同负载对照；本轮没有 opaque 优化或节省毫秒数的实测。

## 8. 建议实施顺序与确认点

1. **B1 内容/呈现契约**：引入通用数字身份、真实内容 revision、不可变引用图和依赖；
   同步迁移生产者、消费者、资源收集和测试，保持单一生产契约。先不加 GPU 像素缓存。
2. **B2 直绘等价**：新组合经现有后端直绘；验证绘制顺序、共同透明度、内部动效、
   输入/任务采用、资源释放、中断和环境变化。测试参考路径留在 tests。
3. **B3 有界 GPU 复用**：先严格策略；透视/缩放单独确认 RasterPolicy 后做有限对照。
   如未守住质量/预算或额外 pass 抵消收益，保留直绘并报告，不固化样本特例。
4. **独立 opaque 通道**：在 B1/B2 边界清晰后作为单独候选验证，或由用户确认提前；
   不与首次 GPU 缓存一起修改，便于分清收益和问题来源。

每一项仍执行：定位成本 → 提案与边界 → 用户确认 → 落地 → 相同负载复测。
用户已确认 B1/B2，随后确认进入 B3。B3 先实施下述严格策略，逐像素质量与成本分开验证。
节点增量布局、分块缓存、Glass 动画、冷 flush、KMS arm/latch 残差维持原开放范围。

## 9. 证据与验证范围

- WSL 当前提交完整构建258 ELF，指纹
  `478143afe793f72cce3f2c36068176226013a167f3931039d878a7550f9ec7ea`。
- 两轮30项 payload 前后全量、单项依赖、五个图形DSO/sysroot、capture逐项核对一致。
  trace 无缓冲丢失，临时进程/trace实例、VT1、seat、getty和原 sessions 恢复。
- v1整体1/2：wrapped冷打开失败；两组warm12/12单列通过。v2原始动画功能2/2，
  两组warm12/12；新增诊断整体仍1/2，owner容量门禁失败，WM观察完整。
- 电源端点混合5/0，按已有私有RAM授权执行，不能称连续健康性能基线。
- 生产源码和安装服务未改，风格检查通过；不是历史全套、GPU像素质量、视觉批准
  或全桌面60FPS验收，也没有 B 的性能成绩。

总证据：`/home/ss/build/prism/validation/retained-paint-detail-analysis-20261013/REPORT.md`。
本文件在目标运行后写入；不把文档补记后的工作区称为重新构建过的完整源码。


## 10. B1/B2 实现边界（2026-10-13）

### 10.1 单一帧入口与不可变内容

保留现有 `DisplayList` 名称和窗口/提交身份，让它承担本设计中 `PaintFrame` 的职责。
`DrawCommand` 增加 `PaintInstance`，图元与内容引用在同一个有序序列中组合；不另建
一条旧列表回退管线，也不把节点树发送给 WM。低层直接构造图元仍是此契约的一部分。

`PaintContentPool` 分配 producer 命名空间及单调数字 ID。`Publish` 比较真实命令、
子内容 ID/revision、instance scopes 与可选 local ink；未变化时返回同一不可变对象，
变化时推进该 ID 的内容 revision。退役后不复用 ID，已发布旧帧的引用仍有效。
字体、图片依赖保存为去重闭包；登记版本继续由既有资源协议核对，不由内容 ID 替代。

Scene 的准备线程持有 `PaintBuilderState`，按通用节点身份记录自身图元、子组合和裁剪。
它不进入 `FramePacket`，也不持有 Skia/GPU 对象。绘制 source 比较排除 input enabled、
source/render generation 和父级外部运动；自身图元或内部几何变化仍正常推进内容。
未改变的文字叶保持同一 glyph 数组，父级运动仅改变其外部 instance 或祖先组合。
节点删除/复用会退役对应 ledger，旧帧仍持有旧内容；当前节点和 child range 均有预算。

外阴影 → 内容与有序子节点 → 内阴影/边框保持原绘制顺序。公共 clipping、opacity、
transform 仍按原组合边界执行；不能将共同 opacity 逐图元相乘。任务保留与 popup 帧
统一持有内容引用，原输入、环境、任务采用和资源释放协议继续有效。

`local_ink` 是可选的已证明值；本次 Scene 不猜测文字或阴影边界。未知值继续使用 A 的
后端实际 ink 分析与保守回退。B1/B2 没有纹理缓存、密度策略或跨帧 GPU 表面。

### 10.2 所有消费者使用同一 painter order

`PaintCommandView` 只读展开有序引用。图元和 glyph 数组按地址引用；只为 instance
外部 scopes 持有配对的 push/pop。重复 DAG 子内容在每次出现时都绘制，局部内容
不能关闭调用者 scope。空引用、非法身份、循环、越界深度/命令数和失衡作用域拒绝。
图深度1024层与 graphics scope 深度256层分别设限，避免组合层数侵占绘图栈预算。

CPU/GLES 回放、资源检查/上传、opacity bounds、损伤、帧图片收集和任务字体资格
均通过此视图处理。跨独立 producer 的像素相等性比较实际图元，不因 namespace 或
frame metadata 改变就强制重绘。非法图仍通过 renderer 原有失败返回处理。
WM 和 Wayland wire protocol 无新增依赖，也没有按应用名、控件名或任务类型选缓存。

### 10.3 独立验证与后续

测试目录保存检查点 `29fd202` 的独立图元 producer，仅作为等价参考，不进入生产库或
安装包。新增内容契约、Scene 身份/生命期/绘制顺序及 CPU/GLES 实像素对照测试；
既有断言通过测试专用辅助展开，实际 renderer 输入保持内容图。

验证要求：相同后端中新图与独立参考像素一致，覆盖透明重叠、透视、轮廓与阴影、
已保留任务组合和重复共享实例；同时检查局部 repair、资源取消登记、非法图拒绝，
以及输入元数据变化不复制 glyph、真实颜色改变不污染旧帧。目标测试结果另行记录，
WSL 交叉构建成功不等于 Pi 测试通过。

B3 后续独立确定候选粒度、RasterPolicy、GPU 条目/字节/在途预算与退役规则，并做
真实 owner/panel 负载的质量和成本对照；此处不提前承诺 60FPS 或选择全部节点纹理化。


### 10.4 本轮结果

WSL GCC14 ARM64 完整构建261 ELF，冻结输入指纹
`0bb42722f6ffaf640eaacf0f00a206f6ba07ed796a51d22ea785e78a418ffd4b`。
主机契约3/3；Pi原生/GPU专项35/35。内容图与独立图元参考在CPU、GLES(V3D)各自
后端内整图像素一致，包括共享透明度、透视、轮廓/阴影和保留面板；局部repair及深层
资源检查通过。真实Notepad headless Wayland/V3D 原有四流程4/4，包含真实鼠标/键盘、
任务/像素采用、文件业务IO与WM关闭。它不是实体屏视觉批准或FPS测量。

首次专项34/35保留：新增测试误用空NodeId（index=UINT32_MAX）表示删除槽位，经
GDB定位后修正合法删除/重新分配夹具；仅paint_scene_test ELF改变，260其他ELF未变。
原生应用首次即通过；归档时SSH locale警告混入gzip，保留原损坏归档，分离stdout/
stderr重新取回同一次结果，未重跑应用。回读报告与原target.log逐值相同。

两轮单位payload整轮前后全量和单项依赖均一致；最终49项192,361,450字节，原生
23项15,765,915字节，四图形DSO及字体前后一致。临时进程/运行目录与WM正常回收，
正式服务/原Pi项目/缓存/sessions/Windows备份未改。端点均0x50000/current_flags=0，
不将端点采样解释成连续供电健康。风格检查601生产/255测试、最大生产文件687行通过。

B1/B2关闭本阶段实现与专项等价门槛；GPU缓存B3、opaque、实体KMS/视觉批准、
性能对照与历史全套范围分别保留。总证据：
`/home/ss/build/prism/validation/paint-content-summary-20261013/REPORT.md`。
目标结束后仅补记Markdown；非Markdown输入/index/构建与资源身份另核对，不将补记
后的工作区称为新目标测试或宣称B3性能收益。

## 11. B3 首轮严格策略（2026-10-13）

### 11.1 资格由通用绘制语义决定

`GlesRendererOptions::paint_cache` 接受 typed `PaintCacheOptions`，默认 `Disabled`；
`ExactIsolation` 为显式选择。CPU 后端继续同一图元直绘。没有按应用名、控件名称、任务
角色或主题名判断，也没有让 WM 读取内容图或持有客户端缓存。

首轮只替换 `PaintInstance` 外部 scopes 中已经存在的部分透明组（0 < alpha < 1）。
将任意图元新打成一组会改变 8-bit source-over 的量化顺序，不能冒充严格等价。
入组设备 CTM 和组内 CTM 必须是精确整数平移或恒等；平移绝对值最多 1e6。
alpha 与外部整数平移可跨帧变化，组内 suffix scopes 的变化参与 key。
目标为无 MSAA、RGBA8888 premul、无色彩空间、默认 surface props；复用为 1:1 nearest。
任意缩放（包括 1.0001）、分数平移、旋转、透视和多重采样均回到原直绘。

Renderer 从实际图元/字体/图片验证完整 ink，使用**该次原直绘的 OpacityLayerHints**
向外取整并反移为局部 raster bounds，不以 producer 可选 ink 推断覆盖。原 hint 中因
opacity 0/1 scopes 保留的额外范围也参与边界，不能换成更紧的自算范围。
完整 guarded bounds 必须包含在目标、当帧 repair 联合区域和每个祖先硬矩形 clip 内；
圆角 AA clip 还要证明额外保护边距在圆角内部。未知轮廓裁剪不能仅用 AABB 证明。
已有祖先部分透明隔离亦回退，避免嵌套 device 原点歧义。组内自带裁剪按原样烘焙。
缓存永不只保留 cropped 的部分；不满足完整包含条件即直绘。

该条件保证原生 saveLayer 不因 viewport/repair/clip 缩小或重定位，原有效 raster CTM
`entryTranslation - deviceOrigin` 与后续资格分析的 `-localOrigin` 精确相同。仅检查外部平移
为整数并不足够：浮点 glyph 位置接近半像素边界时，不同离屏原点可能改变取整。
这是一项资格证明，不通过放宽像素比较阈值掩盖误差。

冷帧沿原 painter 执行，不另建精确尺寸 surface 重绘。预留后，在原 `PopOpacity` 前
冻结已完成的 native device，并以不复制的 `snapSpecial` 保留现有纹理和逻辑 subset；
原 restore 始终继续。暖帧沿原生 `drawSpecial` 的设备整数坐标路径合成，使用同一
RGBA8 backing、subset、默认 nearest 和 alpha。无纹理、NoPixelsDevice、环境不符、
保留失败或元数据异常即继续原恢复，不分配替代目标来强行命中。

原因是同一逻辑 bounds/CTM 不代表相同 backing：固定 Skia 的 native 隔离使用 kApprox，
另建 kExact surface 会改变 GPU 投影与 AA 浮点计算。大坐标反向平移的反例曾出现
89 个颜色通道相差 1；仅改设备坐标合成未消除。原生保留避免复制这套后端规则和新增
冷帧 raster pass。局部 hint 的整数化也直接使用固定 Skia 的 `skif::RoundOut`。
这些私有 Skia 适配集中在 Renderer 内，不传到 SDK、UI、资源契约或 WM。
首轮拒绝 blur > 0 的阴影和组内部分透明隔离，避免新增未计入预算的 filter/saveLayer
临时目标；opacity 为 0/1 的 scopes 不增加离屏隔离，仍可直通。

此策略不涵盖当前 Notepad 翻起的透视阶段，也不证明其约 30FPS 问题已解决。
透视/缩放需要另行确认密度、采样、放大上限与终态重光栅规则，不能偷偷降质换缓存命中。

### 11.2 身份、失效和生命周期

key 包含内容数字身份与 revision、入组后的 scopes、实际完整 raster bounds、资源
ResourceTable epoch、目标 lifetime/resize generation 和尺寸；cache 所有者本身隔离
context lifetime。资源、内容 revision、目标环境变化或 CPU 内容过期都退役旧条目。
全局资源 epoch 是当前保守失效；不拿 UI ImageVersion 代替 backend 资源身份。

`PaintCommandView::Instances()` 发布原图实例的只读范围：`[begin, content_begin)`
为外部 pushes，`[content_begin, content_end)` 为内容，`[content_end, end)` 为逆序
pops；均为扁平图元视图的半开区间。同内容多次出现分别记录，仍按 painter order。
跳过缓存组时同步推进所有 opacity hint 索引，不能错用后续透明组的边界。

GPU image、surface、Skia 对象只在 Renderer/context 所在线程操作。UI、FramePacket
只持有不可变 CPU 内容。缓存条目弱引用内容，帧仍通过原强引用保持有效。
退役 image 和失败保留的预留容量在 GPU 完成前继续计入占用；命名 finished callback
持有独立 shared atomic token，不捕获 Renderer。轮询 Skia 完成，不做 CPU 等 GPU。
正确 context 下 Close；错误 context 下先 Abandon，再释放 CPU 引用。

### 11.3 预算、失败和观测

默认总专用容量 16MiB、4 条目、单层预留 8MiB、最大物理边 2048，每帧最多一次保留尝试；
阈值为至少 8 个绘制图元或 64 glyphs。失败尝试也消耗当帧额度。达到条目/字节上限时
直绘；LRU 只在新帧准备阶段退役，不把在途条目立即当作可用容量。

保留前进行尺寸和整数溢出检查，以同一固定 Skia `MakeApprox` 得出 native 物理 backing
尺寸，预留 `2 * backingWidth * backingHeight * 4 + 2048` 字节：RGBA8、可能的 stencil
（最多 4 bytes/pixel）、16×16 stencil 兼容探测目标。不把逻辑 ink 面积当作物理字节。
默认 props 无 dynamic MSAA；stencil 与 RT 同尺寸，GLES 为 STENCIL8 或
DEPTH24_STENCIL8。当前保持全部保守预留，不因未实例化时看不到 stencil 就提前减账。
原 native 层是 budgeted Ganesh 资源；glyph atlas、path mask 和原 Renderer 共用池
不属于该专用容量，color/stencil 等 scratch/keyed 附件在条目释放引用后也可能留在池内。
完成 token 允许结束本条目在途计费，不证明驱动物理内存已释放。
原 32MiB resource cache limit 仍是软限。
这不是对驱动实际 VRAM 的硬上限声明。

保留时核对真实 native device 的 CTM、逻辑尺寸、texture-backed proxy、物理 backing、
采样数、格式、subset；非纹理目标不得借 `snapSpecial` 触发复制。若 backing 违背固定
契约，记录 `backing_contract_failures`，停止后续保留与复用并直绘，已有在途计费继续。
普通保留失败、CPU 元数据异常或容量不足沿原直绘；不能清掉在途计费再继续保留。
失败帧与目标释放退役对应条目；同一帧旧/新 revision 共存时退役操作须幂等。

`GlesRenderStats::paint_cache` 暴露候选、hit/miss/build、策略/预算回退、失败、复用
draw/glyph、驻留/退役/峰值字节与活条目。没有新增 DSL 缓存开关、Host 协议字段或
面向用户的实现参数；默认桌面启动链仍 Disabled，是否启用由同负载质量与成本决定。

### 11.4 验证顺序

1. WSL 完整交叉构建及风格门槛；编译通过不等于目标通过。
2. Pi 原生 V3D 的独立 disabled 参考：cold/warm 全像素 exact、alpha/整数相位、
   内外裁剪、后续 opacity hint、资源/目标失效、局部 repair、容量/在途/保留失败/Abandon。
3. 同构建的 B1/B2 与 Renderer/Scene/任务/输入相关专项，以及真实 Notepad 原门槛。
4. 单独运行无读回性能 probe，按相同时间采样交替 on/off；分别记录 Render 线程 CPU、
   Render wall 和含 `glFinish` 的完成 wall。该完成 wall 不是 pure GPU execution 时间，
   surfaceless 结果不是 KMS/显示器 FPS。
5. 记录真实负载适用性；不把可缓存的合成样本收益推广为透视翻起或整个桌面收益。

测试及 probe 仅在 `tests/`，不进入生产包。结果和失败修订如下。

### 11.5 本轮结果与下一项

冻结完整构建指纹 `bfa7068bf16614475cc6c8449025237484e8ceefc9d93f58d99ae7d26e3c5068`，
WSL GCC14 ARM64263 ELF；Pi V3D严格质量专项全像素exact、相关36/36通过。
真实Notepad原Python harness：默认关闭4/4、派生测试显式ExactIsolation4/4；后者247
成功Render事件、4Renderer、338候选均策略回退，hit/build/budget/error为0。计数没有
细分策略拒绝原因，不把338全部说成透视；真实本轮负载没有缓存收益。

初次独立重绘实现通过早期样本，但补全大坐标非二进制小数后出现89通道/max1差异；
设备坐标合成单改仍失败。旧冻结外部探针9case/27RGBA显示glyph-only均exact，只有
大坐标RRect/combined失败；输入、实际CTM/clip、逻辑87×39相同，native物理128×64，
独立缓存87×39。物理尺寸为明确观测差异，未做padded-backing单变量因果对照。
最终保留原生隔离消除了该不等价重绘路径，所有新增正反例exact，失败记录未删除。

1920×1080独立合成样本162draw/3072glyph，三组交替配对，alpha/整数移动同时间取值。
每模式1冷帧、8预热、48计时帧，max_layer提高到16MiB但总预算保持16MiB。
首轮round0波动已保留；同ELF在校验后静置5秒重复，三组相近，合并结果：

| 指标 | Disabled P50/P95 ms | ExactIsolation P50/P95 ms |
| --- | --- | --- |
| Render线程CPU | 1.857 / 1.923 | 0.888 / 0.916 |
| Render wall | 1.861 / 1.926 | 0.890 / 0.919 |
| 含glFinish完成wall | 9.381 / 9.446 | 3.917 / 3.959 |

每on模式1次保留/56hit，驻留/峰值保守预留12,584,960字节，retired0。上述完成wall
不是pureGPU/KMS/FPS；合成收益不推广为真实翻起或全桌面收益，冷帧热身单列。

units50文件201,506,538字节、native23/24文件15,841,947/16,261,607字节、成本各15
文件10,105,522字节，payload前后及单项声明依赖、四DSO/字体核对一致。native进程/
WM/短运行目录回收；正式环境未改。端点电源多5→0，沿既有有限私有RAM授权；settled
成本run前0，不称连续健康电源。风格608生产/259测试通过，最大生产687行。

**B3首轮严格策略完成，生产启动链继续默认Disabled。** 本轮记录时的下一项为独立确认透视/缩放
RasterPolicy（密度/放大上限/采样/终态重光栅/回退），再做真实Notepad质量及连续
KMS/V3D成本对照。opaque另行处理；不闭合历史全套、旧SIGILL、实体视觉或60FPS门槛。
后续设计提案见 [透视与缩放运动的 RasterPolicy](PROJECTED_RASTER_POLICY.md)：通用阶段/
包络意图、固定密度 canonical raster、终态原生提交、原因分项与 R0–R5 实施顺序。
该提案日期为2026-10-14，未实现/启用，也未产生新的目标测试结论。
2026-10-14用户修订首版方向：保留本轮内容复用实现与证据，暂缓客户端 RasterPolicy，
先以通用父子/dialog/modal 关系在 WM 投影最新客户端 surface；见
[当前主线及 W1–W4 顺序](WM_SURFACE_PRESENTATION.md)。
完整证据与失败修订：`/home/ss/build/prism/validation/paint-b3-summary-20261013/REPORT.md`。
本结果为目标后Markdown补记，另核其他源码、index、构建及资源不变，不称补记后新测试。


## 12. 首版窗口运动方向调整（2026-10-14）

用户决定首版窗口运动由WM处理最新客户端surface，当前W1–W3已完成并通过Pi相关
42/42、真实Square Light Notepad4/4与Provider14/14。旧客户端任务Timeline/Paint/
同buffer窗口投影已从生产构建与安装接口撤下并[封存](archive/client-task-projection/README.md)。
本文件B1/B2、默认Disabled的严格B3及原始实验数据保留；客户端RasterPolicy R0–R5暂缓，
不继续作为当前窗口翻起主线。通用内容、局部opacity、子树变换仍可用于应用内部效果。

新WM路径包含组内容、投影与原生scene合成，功能通过不代表已减少GPU作业或达到60FPS。
下一项是W4实体视觉与独立帧成本，按测量分析客户端/WM各阶段后再确定优化。
见[当前方案与结果](WM_SURFACE_PRESENTATION.md)。本节为目标后的Markdown方向补记，
不复用原B3数值来声明新窗口投影的性能收益。
