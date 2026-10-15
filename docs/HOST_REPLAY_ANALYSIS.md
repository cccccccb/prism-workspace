# Host Replay CPU 回退归因与实施方案

日期：2026-10-15。保留 `host-replay-analysis-baseline-20261015`（362036b）；完整生产
构建仍为 f26e883 / 267 ELF。本轮没有修改生产 C++、Skia、WM、系统库或正式桌面。
计时和三种实验均为仓库外源码镜像，使用同一 GCC14 ARM64 工具链及原库链接。

## 结论

当前 Host 没有在 EGL 配置选择中请求 stencil，真实窗口 framebuffer 为
**stencil=0、samples=0、FBO=0**。现有 skia_damage_test 的离屏像素测试却明确请求
8 位 stencil，两者能力环境不一致。局部损伤启用复杂 region 后，这个缺口暴露为
昂贵的裁剪准备，时间记在触发准备的绘制调用上。

保持 Replay、精确损伤和 buffer age 历史不变，仅在外置实验中选择 stencil8 EGL
配置，真实目标变为 **stencil=8、samples=0、FBO=0**。无观察器生产负载 A/B/A/B
客户端 CPU 均值降低 **7.65%**，工作段耗时降低 **3.54%**；真实 Wayland 整目标像素
对照通过。这是当前优先实施方向，不需要修改 wlroots 或 Skia，也没有 Pi/主题/应用分支。

此实验尚不是生产修复：它直接要求 stencil8，未完成跨设备能力选择与无 stencil 回退。
而且相对之前 07e9103 的跨轮参考，CPU 回退仍未全部消除。生产默认和旧性能基线保持。

## 分段计时与反证

第一轮保持现有行为，生产／计时／生产共三会话。生产 warm10 CPU 为
2081.73/2135.97ms，计时版2290.03ms，有约8.6%观察器扰动。下表为计时版50次root绘制
的累计线程 CPU；各层嵌套，不能把所有行相加。

| 阶段 | CPU ms |
| --- | ---: |
| Replay | 428.44 |
| 校验 | 11.61 |
| 修复区域规范化 | 0.31 |
| 安装修复裁剪 | 1.55 |
| 裁剪下清屏 | 153.61 |
| 透明层边界准备 | 12.58 |
| 绘制命令回放 | 241.51 |
| 其中900次圆角填充 | 133.97 |
| 其中490次文字绘制 | 40.70 |
| flushAndSubmit | 84.14 |

**实验一：合并修复区域为外包矩形，未通过像素门槛。**修改只作用于实际 repair，
同步送入 EGL 声明，content history 不变。1 buffer通过；2 buffer 的 fractional hard
clip fringe ink 场景在(327,172)出现RGBA `(58,45,81,129)`，完整参考为
`(57,45,79,128)`，超过既有容差。立即停止，未运行其性能对照，未放宽像素标准。

**实验二：在安装复杂裁剪前按原来的互不重叠修复矩形清屏，通过像素门槛但无CPU收益。**
原修复区域、绘制裁剪及历史完全不变；skia_damage_test和paint_graph_render_test通过。
生产A/B/A/B CPU为2091.50/2087.61/2100.17/2133.74ms，均值未改善。
计时清屏从153.61降到4.41ms，但FillRect从6.81升到167.75ms，Replay仍为429.80ms。
说明主要成本被推迟到后续绘制，不能把局部scope变快等同于节省工作。

## EGL 能力对照

实际实现链路，源码与SDK哈希记录在证据目录：

- `prism/platform/wayland_client/wayland_egl_context.cpp` 的 Open 只约束窗口/GLES3/RGBA，
  没有 stencil 要求；`gles_renderer.cpp` 确实读取实际 GL_STENCIL_BITS 并传给 Skia，
  没有伪报目标格式。
- 当前固定 Skia 的 `Device::clipRegion` 把非矩形 region 转成 boundary path；
  `ClipStack` 在绘制应用裁剪时选择解析裁剪、stencil 或软件 mask。
- `GrGLRenderTarget::canAttemptStencilAttachment` 不允许为外部借用的普通 FBO
  随意添加 stencil。没有 stencil 的默认 framebuffer 会使对应裁剪进入软件 mask 路径。

上述源码路径和“成本随首次绘制移动”的计时一致。能力A/B证明 stencil 选择是本负载
CPU回退的主要因素之一；本轮没有对 Skia 内部函数逐个采栈，不能把某个外层scope
全部时间精确记给 render_sw_mask。

外置实验只在 EGL 请求中增加 stencil8，Replay 保持生产版本。固定同一生产WM、
资源、业务模块与warm10负载：

| 指标 | 原配置1 | stencil8实验1 | 原配置2 | stencil8实验2 |
| --- | ---: | ---: | ---: | ---: |
| 客户端CPU，ms | 2075.51 | 1909.64 | 2086.73 | 1934.23 |
| Host UI CPU，ms | 1347.04 | 1361.71 | 1342.62 | 1375.05 |
| 工作段耗时，s | 5.252 | 5.114 | 5.385 | 5.147 |
| root绘制次数 | 50 | 51 | 49 | 51 |
| 修复像素 | 10647240 | 10647580 | 10649768 | 10650448 |
| 全屏修复 | 0 | 0 | 0 | 0 |
| child像素提交 | 20 | 20 | 20 | 20 |

总CPU均值2081.12→1921.94ms（−7.65%），UI CPU约+1.75%，工作段耗时−3.54%。
不能把渲染侧收益宣称为UI同步事务或鼠标延迟改善。与上一轮07e9103生产均值1826.55ms
相比仍高约5.2%；这是跨轮参考，不是本轮直接A/B，不能宣称全部回退已闭合。

stencil8诊断50次root的Replay CPU为115.36ms，清屏5.25ms，圆角填充4.26ms，
DrawCommands 80.50ms。总root Render降至309.31ms，但flushAndSubmit从第一轮
84.14升至182.63ms，仍需继续归因。这个CPU提交阶段包含Ganesh和驱动工作，不能
称为纯GPU耗时。补充原配置同规格观察确认50个root目标均stencil0；实验50个均stencil8，
两者samples均0，没有通过打开MSAA改变比较前提。

## 像素与环境验证

stencil实验通过原skia_damage_test的1/2/3 buffer轮换；随后在受控物理WM内运行
`skia_damage_test --wayland wayland-prism-0`：**103场景、104次整目标读回**，79次局部、
14次全修复、11次空修复。原生目标1892×900，真实buffer age生效；包含4次未知age
和3次诊断age覆盖。最大RGBA差为1，透明像素保持精确，沿用现有数值门槛。
这不是全部相关64项的重跑，也不是USB到光子、持续motion或纯GPU验收。

本轮共14个成功物理会话、4份完整trace，载荷/系统库/外部wlroots映射以及进程/VT/seat
恢复检查通过。保留外包矩形失败原件；另有实验初次编译漏include的失败日志。
可选基线格式观察使用了runner不支持的selector，在本机拦下，没有执行该目标动作；
随后用独立载荷和受支持selector完成了一个补充物理观察。

沿既有有限RAM授权记录供电：28个物理会话边界读数中27个current_flags=0、1个为5。
不能称为健康供电或跨硬件性能定稿。只回收两个已结束、WSL归档逐文件验证且无进程引用
的本轮Pi私有实验载荷，原日志、trace与归档完整保留，没有做Pi广泛清理。

## 具体落地方案

1. **修正EGL目标能力选择，作为独立实现提交。**在RGBA8/GLES3/窗口能力约束下，优先
   选择可提供足够stencil的配置，明确避免意外引入MSAA或不必要的depth要求。不能只
   依赖eglChooseConfig的第一个结果；检查实际配置和当前framebuffer的stencil/sample
   能力。设备没有可用stencil配置时，保留明确的正确性回退，不能使所有无stencil盒子
   无法启动。能力回退属于硬件适配，不是旧版本兼容，不增加内部产品/协议版本。
2. **对齐测试与真实部署能力，单独提交。**补EGL选择/失败/回退单测；像素门槛显式
   覆盖stencil0、stencil8以及真实Wayland目标，记录实际格式，不能仅凭请求值或pbuffer
   通过判断窗口环境正确。补窗口resize、多surface共享context、目标生命周期和关闭
   回归。正式配置选择与回退完成后统一完整相关测试和Pi A/B/A/B。
3. **继续分解flushAndSubmit剩余CPU。**按Ganesh编码、GL调用及驱动等待拆分，并用
   非阻塞timer query/fence验证GPU完成时间；不能用glFinish串行化生产流程。评估新增
   stencil存储和工作量、RSS/显存压力，以及其他ARM/x86设备。不改供电策略，不打
   私有Skia补丁来绕过当前应用侧能力契约。

两个被否定的实验不进入生产：不扩张repair换取未验证的数值差异，不仅挪动clear去
隐藏热点。精确内容损伤、buffer age历史及child/root接管屏障继续保留。Host有界事务
和增量快照仍是独立工作，不能用此次渲染能力修复替代。

## 证据与复现

`/home/ss/build/prism/validation/host-replay-analysis-20261015` 保存基线、完整构建记录、
原库/计时镜像构建输入与命令、所有payload/captured归档和分析脚本。

- 根目录：Replay分段、逐类命令计时及生产前后对照。
- `bounds-experiment/`：外包矩形像素失败，性能未运行。
- `clear-experiment/`：原区域清屏的两项像素回归、五会话及热点迁移证据。
- `stencil-experiment/`：无观察器A/B/A/B、能力观察和真实Wayland像素oracle。
- `baseline-format/`：原窗口stencil0补充观察。
- `skia-source-evidence.json`：固定SDK源码位置、Git提交及相关文件哈希。
- `FINAL_CHECK.json`：完整267 ELF、生产源码未变、会话/trace/像素门槛汇总。

各目录analyze.py可离线重算；编译命令和输入哈希在build-record.json中。不要盲目重跑
带stage/部署动作的脚本覆盖既有轮次；新测量应建立独立证据目录并保留原始失败记录。
