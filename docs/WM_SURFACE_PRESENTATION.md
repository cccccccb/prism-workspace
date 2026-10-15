# 首版窗口投影：由 WM 呈现客户端 surface

日期：2026-10-14。**W1–W3 已接入，Pi 专项42/42、真实Notepad4/4与Provider14/14通过；W4实体视觉、12项材质/能力降级与独立DRM成本采样已完成；性能仍待分项优化。**
客户端已有 PaintContent 与严格 GPU 复用保留；旧任务窗口投影运行链已移除并
[封存源码/测试/设计](archive/client-task-projection/README.md)。共享投影数学与通用绘制能力继续有效；
[客户端 RasterPolicy 提案](PROJECTED_RASTER_POLICY.md)暂缓，不继续 R0–R5 主线。
本节以下的架构边界继续有效；新增实现与验证范围见第7节。

## 1. 责任划分

客户端按自己的内容状态与动画生成正常窗口 buffer。WM 对当前可用的最新已提交内容
执行窗口整体透视、缩放、平移和透明度；纯窗口运动不要求客户端每帧重新绘制。
客户端提交新内容后，下一次合成采用它，不冻结打开期间的主窗口，也不暂停内部动画。

```text
同一个 App Host / Scene / 业务模块 / render worker
    ├─ 主窗口 surface：正常内容与内部动画 → 最新已提交 buffer
    └─ 对话框 surface：正常面板内容       → 最新已提交 buffer
                         ↓
WM：父子关系 + 普通/对话框/模态语义 → 主题动效取值 → GPU 投影与输出
```

WM 不读取客户端控件、DSL 节点或业务请求；客户端不提供逐帧窗口投影矩阵。
窗口级动效由 WM 按单调时间求值，应用内部动效仍由原动画系统求值。
主题的动效参数可通过现有编译后的 typed 数据提供，不能在 Renderer 中判断主题名称。
窗口级视觉和客户端控件/子树视觉分别归各自所有者，不对同一窗口叠加两次开合投影。

## 2. 必须先分离的 surface

迁移前文件任务和确认任务由 `BeginOwnerTask` 在应用 Scene 内建立局部模态。
旧 `ApplyOwnerTaskMotionPaint` 和 `ComposeTaskPaint` 将正文及面板提交进同一个根 buffer。
WM 无法从这一张纹理恢复两个独立窗口，直接投影会把它们一起变换。

应由同一个 Host 将任务面板导出为独立 dialog surface，保留现有业务、绑定和 TaskSession。
复用已有单 connection、多 GPU target、独立损伤/资源/采用的基础。
**独立 surface 不增加业务进程、ClientApplication、Scene 或渲染线程。**

当前 `WaylandWindow::Open` 会新建 connection，不能直接再调用一次来实现共享父子窗口。
需要能够借用父连接的 dialog target。已有 `WaylandPopup` 可借鉴连接与 target 所有权，
但 Popup/Menu 的定位、关闭与输入语义不能直接套给模态文件任务；当前 popup 导出还会
明确拒绝活动 OwnerModal，不能把这条限制删掉就称完成迁移。

### 独立对话框的绘制边界

Dialog 导出后是独立顶层 surface，源 Scene 的根窗口装饰不再裁剪它的外阴影、
抗锯齿边缘或材质。导出校验仍检查所有祖先的变换与透明度；仅 Dialog 可以跨过
源 Scene 根窗口的 clip/contour，根节点自身为 ScrollView 时仍保留内容 viewport 裁剪。
所有非根祖先的 clip、contour 与 ScrollView 限制继续有效，Popup/Menu 的原有规则不变。
这是 surface 边界规则，不按应用、主题或控件名称判断，也不通过裁掉阴影让校验通过。
首版仍要求对话框正文尺寸可放入父窗口，保留身份、资源、尺寸、输入与采用屏障校验。

窄 BSP 窗口也必须覆盖该规则：例如宽 622 的父窗口内显示宽 600 的对话框时，
正文可用不代表包含外阴影的绘制范围能放入根窗口裁剪。独立 surface 应保留完整绘制范围，
首次子像素采用后才从父 buffer 排除；导出失败必须明确记录静态内嵌回退，不能当作 WM 动画通过。

## 3. 通用窗口关系

优先使用 `xdg_toplevel.set_parent` 表达父子归属，使用目标 sysroot 已有的
`xdg-dialog-v1` 标准协议表达 dialog/modal 提示。首轮已接入该协议；
wlroots 0.18 当前头文件也没有对应 manager helper，项目通过小型协议适配接入，未修改 wlroots。
沿用外部协议规定的版本检查，不增加 Prism 产品、SDK、语法或 ABI 版本。

| 窗口语义 | WM 行为 |
| --- | --- |
| 普通主窗口 | 按现有 BSP 规则管理 |
| 有合法父窗口的 dialog | 跟随父窗口工作区/输出，在其上方呈现，不插入 BSP 分割树 |
| modal dialog | 额外约束父窗口交互；显示/关闭触发通用窗口开合动效 |
| Popup/Menu | 保持已有锚点、关闭及输入规则，首轮不迁移为 dialog |
| Desktop/Topbar/Dock 等 Shell | 保持已有可信启动授权，不让普通 dialog 声明取得 Shell 权限 |

只相信真实 Wayland 对象关系，验证父窗口存活、归属合法、无循环；首轮每个主窗口最多
一个活动模态对话框，嵌套另行设计。不按 app_id、标题、PID 字符串或 DSL 控件名分类。
当前 launcher 的 Shell role 注册只消费一次，child 不因同 PID 自动取得授权；
合法 child 的运行实例归属应由已验证父窗口派生。
modal 提示不替代客户端 TaskSession/局部模态门禁，业务仍须过滤无效父窗口操作。
点击被模态阻止的父窗口只激活它的合法对话框，整组鼠标按下/松开不进入父窗口控件；
已有客户端 grab 或系统窗口拖动继续拥有自己的输入序列。其他应用仍可正常激活。
标准关闭命令发给实际焦点窗口：焦点在 dialog 时关闭该 dialog，并由 Host 取消对应任务；
它不冒充父窗口的关闭请求。父窗口的重复关闭合并仍属于其业务关闭契约。

## 4. WM 呈现接口与首版效果

以通用窗口呈现对象封装：源 surface/子 surface 的有效内容、目标几何、投影/opacity、
运动状态和最近成功输出提交的呈现值。使用现有动画时钟与投影数学，不引入第二套 Timer。

首轮只实现主窗口 + 单模态 dialog：

1. dialog 有可用首帧后触发进入；父窗口退后/缩小，dialog 做平面透视翻起。
2. 运动期间父窗口和 dialog 的新 buffer 正常更新；纯变换只调度 WM 输出帧。
3. 退出沿最近成功提交的运动值开始；dialog 已 unmap 时，仅退出视觉可保留最后有效 buffer。
4. 退出完成恢复父窗口；对话框不改变原 BSP 分割。Reduced motion/资源不支持时直接显示或隐藏。

首轮沿用当前鼠标/键盘门禁：dialog 运动期间禁用其控件激活，稳定后开放；父窗口在
模态期间不可激活，其他应用仍可交互。输入按最近成功输出提交的呈现状态处理。
不要用未提交的新矩阵命中旧画面；未来允许运动中交互时再扩展通用逆映射。
触控暂不接入，不扩大当前开发范围。

## 5. 当前 wlroots 后端的实际限制

现有 `SurfaceGeometry` 已支持 WM 侧二维尺寸/位置运动和提交后命中；
`SurfaceFade` 有退出 buffer 保留，`SurfaceEffects` 有 GLES shader 与局部输出 buffer 基础。
但 wlroots 0.18 的 scene/pass 只有矩形目标和离散旋转/翻转，**没有直接设置任意透视矩阵的接口**。
需要在 WM 内补 GPU 投影适配，不能用 `set_dest_size` 冒充透视。

理想路径在输出合成中直接采样客户端纹理投影。首轮若沿用原生 scene 提交，可能先将
投影写入局部透明 buffer，再由 scene 合成，因此会引入局部离屏 pass；
需要窗口组时，还可能增加组内容合成，不能只统计最后的投影 pass。
“一次整体投影”描述变换语义，不承诺整个 GPU 链只有一个 draw、零额外目标或稳定60FPS。
首个独立原型应明确实际 pass 和面积，再决定是否值得改输出合成入口。

普通单 buffer 窗口可直接使用其源内容。存在子 surface、重叠透明内容或 WM 装饰时，
必须保留顺序与共同 opacity；不能逐叶乘 alpha 冒充整窗透明度。需要时先合成窗口组。
无法支持的纹理类型或窗口组首轮采用无投影显示，不能回到解析客户端控件来拼补。
WM 绘制的材质/边框需与对应窗口一致呈现；复杂动态 backdrop 的投影空间暂不扩展。

原始 scene 节点用替身展示时，需保留源 surface 的输出可见性与 frame callback/呈现反馈。
当前 callback-only 提交依赖可见 scene_surface 调度；隐藏原节点后若不补调度和反馈，
客户端可能停止更新。这是“不影响客户端内部动画”的必要条件。
沿用 wlroots 的 buffer/fence 生命周期，不从当前 surface 偷取裸纹理后提前释放 buffer。

运动损伤先覆盖旧/新投影范围，复杂情况完整修复；投影期间使用 GPU 合成，
不能把未投影客户端 buffer 送 direct scanout。完成后恢复符合条件的普通路径。
不逐帧 configure 客户端尺寸来制造缩放，也不做 CPU 截图/像素读回。

## 6. 精简实施顺序

| 步骤 | 交付与验证 |
| --- | --- |
| W1 窗口关系 | 同连接 dialog target、标准 parent/modal 适配、BSP 外呈现与焦点；先无动画验证主/子独立更新 |
| W2 WM 投影 | 独立 GPU 原型与通用呈现对象，验证源更新、透视、旧/新损伤、callback、退出与资源回收；统计实际 pass |
| W3 Host 迁移 | 真实任务面板接 dialog target，迁移输入/资源/采用屏障，撤下同 buffer 的对应面板与窗口级投影 |
| W4 实机对照 | 原有业务、鼠标键盘、父窗口持续动画、主题/材质降级与实体视觉；再独立测量客户端/WM 帧成本 |

迁移完成后，任务窗口级投影统一归 WM；客户端通用子树投影 API 可继续用于应用内部效果。
现有实现与证据保留，新路径未完成前不宣称当前桌面已经迁移。
WSL 构建和 Pi 原生验证按既有环境规范执行，测试/probe 仍与生产包分离。


## 7. 首轮实现边界（2026-10-14）

- 平台 `WaylandDialog` 借父 connection 与 Pump，复用唯一 EGL/Ganesh owner；标准 parent/modal
  协议、独立 configure/buffer/input/frame/presentation 和销毁前 GPU 屏障已接通。
- Scene 复用不可变子 surface request/plan/采用协议，通过 typed `ChildSurfaceKind` 区分角色。
  Dialog 按实际内容边界导出，保留已解析文字/编辑器几何；首个子像素采用后才从 root 排除。
  背景效果继续等待 root 清除旧面板的真实像素屏障。
- 同尺寸父/子 activation configure 只更新必要状态；不重开 dialog、不撤销已提交内容。
  同一模态生命周期使用稳定surface token，目录/状态刷新只推进输入epoch，拒绝旧输入，
  保留已显示的子像素并重新采用新输入；不因业务刷新重新创建窗口或重播WM开合动效。
  实际几何、资源与生命周期变化继续校验。首轮 scale=1、保持源布局尺寸；不支持时
  使用 root 的静态面板，无客户端窗口投影回退。
- 布局可用性检查使用完整只读几何描述（scene/version为0），不能作为输入采用或交互凭据。
  root输入快照按真实surface排除已导出的dialog；文件面板刷新仍执行尺寸、clip与文字校验，
  不因采用独立surface而误判控件消失，也不为通过校验重新暴露root命中。
- WM 根据标准父子/modal 关系管理窗口，dialog 不进入 BSP，按 typed 主题参数执行动效。
  状态查询输出窗口呈现摘要，测试据真实输入门禁等待，不按 duration 睡眠猜测完成。
- `SurfaceProjection` 在 WM 内完成组内容合成与透视两个 GPU 阶段，保留顺序和共同 alpha。
  单输出且output scale=1先行，每目标最多4,194,304像素、最大边4096；最多4个活动投影及2个退出对象。
  超限或组内任一准备失败时使用 Native，不阻断业务与客户端更新；这些是增量能力限制，
  不宣称驱动物理 VRAM 的硬上限。
- 原客户端 scene 节点保持 enabled、暂将 buffer opacity 置0；代理负责可见结果。
  通过公开 API 保留客户端输出 membership，并继续 frame/presentation 反馈。
  当前原生 scene 仍可能添加 alpha0 draw，组/投影阶段也有分配成本，后续单独测量。
- 稳定 parent/dialog 保留呈现对象，内容提交唤醒更新；没有动画/内容/反馈需求时停止定时帧。
  退出只保留最后有效 GPU 内容；窗口关闭、取消及资源失败恢复 Native。
  成对资源降级后，等待一次实际成功的Native输出提交才恢复普通输入；修饰键状态持续同步。
- 客户端 `FramePacket` 不再携带任务运动样本或任务退出绘制候选；SDK 不再启动该运动时间轴。
  旧任务专用Timeline、TaskPaint及Scene/Builder同buffer任务投影接口也撤出生产构建/安装；
  通用子树绘制、局部opacity、投影数学及应用内部动效仍可复用。
  业务 TaskSession 与终态输入采用校验继续有效。对应旧源码与验证规则在封存包中，
  新原生门槛验证独立 dialog 与 WM 状态，不伪造旧 reveal 统计。
  保留的 `TaskPresentationState::projection` 是终态绑定的运行时代次，
  不携带几何矩阵，也不驱动客户端窗口级动画。

测试包括平台 fake server、Scene 文本/滚动与采用、标准真实 Wayland dialog 管理、WM GPU
投影和原业务原生探针；尚未执行的目标验证不写为通过。新结果另按冻结源码/构建记录，
不复用封存像素、FPS 或旧逐帧样本的通过结论。

## 8. 冻结构建与目标结果（2026-10-14）

最终WSL GCC14 ARM64完整构建265 ELF，源码指纹
`5047651c496b4e23c1057dd125c1411bda53e2833670c4844b2abefe1920e2da`。
Pi相关专项 **42/42**：平台、Scene、SDK采用/输入屏障、业务生命周期、通用绘制与缓存、
真实标准dialog管理和V3D投影等通过。新增回归明确覆盖同尺寸父activation、首个子像素、
旧输入拒绝、模态父窗口焦点重定向、完整点击吞掉及系统拖动中的多按钮序列。

独立headless Wayland/V3D真实 **Notepad4/4、Provider14/14** 通过。tests-only父进程
通过现有控制通道安装Square Light，客户端核对相同编译主题的SHA；探针记录实际
projected/animating/blocked与settled/input-ready状态，不以等待时长猜测成功。
真实独立dialog像素采用、root清除屏障、鼠标/键盘、文件业务和多owner隔离均通过。
关闭端点区分父窗口恢复Native并成功提交输出，以及owner已退役；后者不冒充动画终值。
此测试启动夹具不进入生产安装；wlroots未修改。

修正过的早期失败完整保留：输入采用夹具、布局描述误用root-only输入、同尺寸父configure
清掉child配置，以及过严的“root必须引用最新child State sequence”断言。
真实业务回归另发现blocked-parent点击不能激活其modal，已通用修复；Notepad旧重复
CloseFocused假设同步迁移为实际dialog取消并保留草稿，再关闭父窗口继续业务流程。
没有为通过这些门槛增加客户端窗口重绘或重新启用旧任务投影。

units56项170,523,618字节、native28项32,201,967字节前后全量一致；每项依赖与
指定图形DSO/字体检查通过。native两个WM、子进程及短运行目录已回收。
供电端点仍有current flags 5→0，沿既有有限私有RAM授权，非连续健康或性能基线。
测试有主动IPC观察，不用于推断60FPS、实机KMS成本、全部主题或最终实体屏视觉。

证据保存在WSL：

- `/home/ss/build/prism/validation/wm-surface-units-5047651c496b-20261014T055652Z`
- `/home/ss/build/prism/validation/wm-surface-native-5047651c496b-20261014T055900Z`
- `/home/ss/build/prism/validation/wm-surface-summary-20261014/REPORT.md`

源码/构建在目标后核对一致；本节结果为测试后Markdown补记，另核非Markdown、index、
CMake和构建资源未变，不称补记后的新构建或新目标测试。
下一步W4：实体屏核对父窗口退后、dialog翻起、连续开合及材质降级，再单独测量
客户端重绘与WM组内容/投影/输出阶段成本，按数据决定后续优化。

## 9. W4实体视觉、降级与成本（2026-10-14）

真实三窗BSP暴露622px父窗口clip拒绝600px面板完整阴影导出的问题，导致静态内嵌而无
WM翻起；已按第2节独立窗口边界通用修复，保留中间裁剪、ScrollView、变换/透明度以及
Popup/Menu限制。用户实体复验“正常了”，相关Pi原生7/7与风格检查通过。
最终WSL265 ELF指纹81782f19e974；视觉前后仅测试夹具ELF变化，264其他ELF一致。

材质11/11及额外组合能力缺失1/1通过。caps全0时，不需backdrop的任务Card仍可导出
独立dialog，由WM Native显示；不能把“效果降级”一律等同于“root内嵌”。文件业务、
真实键鼠、首帧/清屏屏障、Esc/关闭与草稿保留通过。shader/allocator单项故障未注入。

独立实体HDMI1080p60/V3D/compose/Square Light单Notepad采样通过cold、预热3、warm10、
idle与live8门槛。warm10有111Build/90Layout/32root像素+20child像素，98输出提交；
客户端CPU5529ms、其中Host4696ms，WM2750ms。WM滚动147样本frame wall P50/P95
33.79/53.93ms，非warm专属或纯GPU时间。整段97present/8.153s不是动画FPS。
前后idle无像素/输出；live父内容持续更新且child lifetime不变。

电源端点flags5→5，按用户再次确认的有限RAM例外执行，不是健康性能基线。先分项测量
Host Build/Layout触发与WM Capture/Group/Project/Allocate，再确定通用复用方案；不先
接缓存、不冻结live内容。临时物理会话/VT/PAM/seat/原会话恢复，正式VNC与原项目保留。
各轮payload/指定DSO/字体前后与单项依赖一致，旧失败完整保留。

详细指标、范围和证据：
`/home/ss/build/prism/validation/wm-surface-w4-20261014/dialog-boundary-fix/REPORT.md`。
结果为目标后Markdown补记，另核其他源码/index/构建/资源不变，不称新的目标测试。

## 10. W4帧处理与鼠标尾延迟细分（2026-10-14）

本轮只测量与分析，未改生产性能策略。WSL完整265 ELF与W4最终产物逐一相同，
当前冻结指纹31d8fe86cf85（此前结果Markdown变化）；仓库外WM/Host诊断镜像独立构建。
真实DRM/V3D/1080p60/compose的Square Light单Notepad执行原版→诊断→原版对照；
诊断warm10完整119Frame，P50/P95/max 29.57/58.49/64.92ms，71帧超过16.667ms。

父窗口1900×908组内容/投影每次各分配一个目标：62次Prepare共124次Allocate，
1483.57wall/1442.67thread CPUms，占Frame wall51.3%、CPU56.2%。Group分配
600.90/572.60ms，Project分配882.67/870.08ms；不是纯GPU时间、驻留显存或三窗
622px布局的线性估计。SceneCommit另437.36wall/268.68CPUms，差值仅wait_or_preemption。

Host5350.130ms CPU中exclusive DisplayList1005.971ms（18.8%）、任务未展开973.713
（18.2%）、Snapshot744.119（13.9%）、子plan准备残余412.869（7.7%），Layout主计算
277.821（5.2%）。关闭反馈ShowOwnerFeedback候选验证/采用重复构建20次；不能误称
打开Preflight。5330次无修订binding仅60.338ms（1.1%），不是首要热点。
30个Composite-only packet仍有10个真实RootRender，不能按纯State直接跳过其屏障。

额外完整Glass Dark四Shell/三应用桌面，以独立进程60/120Hz各4秒发送240/480次运动，
全数处理、无漏期。原版滚动age最大41/5ms；诊断全事件send→handler P95
1.658/0.651ms、最大34.681/8.939ms（后者非240样本滚动值）。最慢60Hz事件发送时，
同WM线程正执行frame外idle EffectsUpdate，35.716wall/35.708CPUms，结束后约0.200ms
进入handler。内部Notepad材质region无分配，32.727ms中约30.481ms发生在首个Blur之前，
两Blur仅1.452ms、Material0.631ms；依赖Walk/capture提交等尚未进一步分清。
这定位了实际同步材质工作造成的输入排队尾延迟，不能归成模糊shader慢；也不能只看
HandleOutputFrame耗时。hardware cursor元数据不保证主线程被阻塞时仍可及时接收运动。
虚拟输入绕过USB/libinput，未量到实体input-to-photon；单Square静止对照未复现相同尾延迟。

后续按测量→方案→用户确认推进：鼠标先细分材质region的pre-blur阶段；动画优先讨论
通用有界渲染目标存储复用，保留最新源内容，区分producer所有权、consumer lease及GPU
同步，处理动态尺寸/renderer代次/预算；Host按事务和已解析产物分析复用。未接缓存或
另开WM线程，不修改wlroots；不同夹具、嵌套阶段和不同进程CPU不重复相加。

WM/Host trace无丢失，原版对照wall差0.19%～1.09%、client CPU差2.81%～4.14%，
不精确扣除观察器开销。首次Host trace容量不足的失败保留，仅仓库外logger扩容后重测。
三轮payload前后全量/单项依赖、六图形DSO/字体一致；VT/PAM/seat/原sessions恢复，
正式VNC/原项目/备份保留。电源端点仍5→5，沿用户有限RAM例外，非健康性能验收。
完整结果：`/home/ss/build/prism/validation/wm-surface-breakdown-20261014/REPORT.md`。
目标后仅补Markdown，另核非Markdown/index/构建输入不变，不称新目标测试或历史全套通过。

## 11. Glass材质细分与损伤传播方案（2026-10-14）

本轮仅诊断和方案，未改生产性能策略。当前5f3b88455131完整265 ELF与上轮逐一一致。
仓库外镜像添加DependencyWalk、CaptureBegin/Walk/Submit、TextureImport与实际draw
计时，并以有界DTO观察每paint的缓存输入/成功发布历史；不逐帧IO，不改渲染顺序。
真实Glass Dark三应用、DRM/V3D/1080p60/compose，每会话重复三段60Hz×4s，各240事件。

再次复现模糊前尖峰，定位CaptureSubmit29.600wall/29.595thread CPUms，所属
EffectsUpdate36.087ms，匹配鼠标排队30.458ms；内部flush/context/driver贡献尚未分开，
不能称GPU完成或JIT。另有SceneOutputCommit25.352wall/25.344CPUms独立阻塞。
依赖检查+纹理导入在首轮仅占Effects CPU约3.1%，不先做持久texture-wrapper缓存。

决策轮6803span、508decision、601generated dependency零drop/clock/context，495条已有
成功基线generation/key链一致。运动中279hit/106miss，严格分53native依赖变更与53
generated-generation关联；固定material/capture几何/entry size及下层节点成员/顺序稳定。
实际Topbar接收后组，下层generated材质属于Notepad；另53次表示Notepad采样的下层
native依赖改变，非Notepad自身内容。接口设计不使用这些业务名称作判断。
上层关联组CPU159.095ms；若全部可证明冗余最多避免212/424次submit，仅为候选上界，
未量native损伤面积，不能宣称53次全可省、generation唯一原因或鼠标收益已实现。

**拟实施首版：通用generated-material损伤历史与阶段有效性。**

1. native/generated输入统一有界内容identity、mapping epoch、revision和保守损伤查询；
   publication generation继续承担身份/生命周期作用，不能直接代替footprint内内容变化。
2. native或下层generated损伤按capture映射、半分辨率取整、GL_LINEAR支持与实际shader
   H/V kernel halo、material上采样/mask/AA传播到最终输出；无法证明时记full damage。
3. 上层查询footprint不相交时推进observed revision、保留sampled revision，跳过完整
   capture+两blur+material；相交、首次/历史缺口/映射/样式/资源变化仍完整重建。
4. 下层到上层按完整成功结果推进history；失败/销毁/重分配/renderer loss保守失效。
   沿现有固定history界限，不增加client buffer pin；首版不做partial GPU更新或额外raw
   buffer，不改线程/wlroots/画质。需要更新的region仍走当前完整四pass。
5. 用户确认后实现并以完整重建作像素参考，覆盖多级依赖、相交/不相交、halo/奇数尺寸、
   映射/样式/历史缺口/失败/生命周期，再用相同motion负载核实际避免的重建和尾延迟。

纯material失效拆分作为后续能力，本轮固定material变化0；简单合并四个不同target的
submit没有现成公开API。长CaptureSubmit/SceneOutputCommit仍为独立未闭合路径，
损伤传播不能被写成已解决这些必要提交的尖峰。动画目标存储复用仍另按第10节推进。

五会话15段3600事件完整；三轮86/167/167文件前后全量/单项依赖及六DSO/字体一致，
VT/PAM/seat/原会话恢复。多数电源5→5，最后原版5→0，沿有限RAM例外，非健康性能
或实体USB/photon/FPS验收。正式VNC/原项目/备份保留，旧失败与本轮原始证据完整。
详见`/home/ss/build/prism/validation/wm-effects-preblur-20261014/REPORT.md`及同目录
`OPTIMIZATION_PLAN.md`。目标后Markdown补记，另核其他输入不变，非新目标测试。

## 12. WM 基线细化与局部 Blur 范围（2026-10-15）

以 `eba95a77`（`wm-baseline-20261015`）为基线，先完成三项再统一测试：

- `300284f`：v4 `attach(0,0)` 不再误增 mapping epoch；非零偏移与真实映射变化仍失效。
- `1bced6d`：投影存储跨 presentation 生命周期复用，renderer/allocator 事件退休，
  空闲 LRU；保留四槽 reservation、32 池/64Mi 逻辑像素预算、活动借用和在途锁。
  只复用存储，Group/Project 重新清除绘制；空闲驻留增加，不声称实测 VRAM 降低。
- `d09a528`：将可信材质 damage 转为本地 buffer 像素，向外取整/裁剪后提交给 scene；
  结构/几何/首次/失败等保持 full。此步仍完整离屏重绘。

最终 GCC14 ARM64 完整构建 `e38c3ca`，265 ELF。该补充提交只修正新增测试误用零时长
Start，生产 ELF 与 `d09a528` 全部一致。首轮 13/14 失败保留；修正后相关选择 **14/14**，
包含真实 V3D 的 100 次开合预热零分配、旧槽锁、LRU/renderer loss，以及局部 scene
损伤逐像素覆盖和映射变化 full 回退。风格、行数与 diff 检查通过；非全部历史 CTest。

同 Host/应用下，实体 baseline→new→baseline：Notepad warm10 的 WM CPU 为
750/490/860ms，总时长 6.357/6.254/6.551s；结束时滚动 Frame wall P95 为
22.81/16.02/24.24ms。现有 `frame_cpu` 字段实际记录墙钟且包含 cold/warmup，
不能称为 warm10 独占 CPU 分布或稳定动画 FPS。Glass 三段鼠标 WM CPU 合计
870/580/830ms；Capture 次数186/6/172，历史回退93/0/86，新版局部缓存命中77次。
新 WM 个别事件仍有13–15ms整数 age，不能宣称最坏鼠标延迟改善。

独立计时版两个 trace 为19,454/11,586行，零丢失/时钟/上下文溢出。warm10 实际新
分配0次，分配路径CPU1.653ms（上一轮基线80次/229.667ms）。本轮诊断CPU550ms，
生产490ms，计时与调度扰动不能忽略。最长精确输入延迟24.615ms与 frame 外
EffectsUpdate24.919wall/3.882CPUms重叠，其中Blur提交的glFlush累计
21.378wall/0.567CPUms；这是等待/抢占证据，不是纯GPU执行时间。SceneBuild内绘制
仍有170.337wall/54.405CPUms，最后OutputCommit只有53.833/53.509ms。

**局部 Blur 下一阶段范围**：只做几何/样式/映射/资源稳定、history可信的 blur Paint，
覆盖 native 与 generated 下层依赖。实测残余8次局部发布，下层damage41,712/635,160
像素（6.57%），上层5,724/119,784（4.78%），仍完整离屏绘制。应同时局部化
Capture→横Blur→纵Blur→Material，保留现有半分辨率、半径和画质。沿用
`ceil(radius)+16` guard，从最终损伤反推各pass所需halo、半尺寸向外取整和双线性边界，
保持完整坐标系与UV，仅裁剪每pass的clear/draw。

保留每Paint私有result有效内容；当前source被纵Blur覆写，不能把其未重采集区域当作
原始Capture。每次重新准备全部所需Capture halo，所有pass成功才推进history和scene
damage。首次、resize、移动/投影映射、style/mask、history缺口、资源失效/失败重试
都full。首版建议M占目标≤25%且逆推总绘制像素≤全量50%才启用，作为待A/B校准门槛，
不是已测最优值。以完整路径作像素参考，统一覆盖连续/边缘/奇数/多层/变换/失败恢复。
本轮没有实现ROI或缩减guard。

其他方向：以有界异步GPU query分离GPU执行与驱动等待；追踪硬件光标场景的
needs_frame、damage ring和UpdateSceneGraph（本轮712次输出buffer commit、118次
客户端buffer commit，不能直接断言全冗余）；证据充分后再研究pass组织、renderer级
program/texture缓存。不要直接删flush、增加无界缓存或先扩散到Host。

六轮生产对照+两轮诊断，共2880次输入完整；载荷、指定DSO/字体、进程回收与物理
VT/PAM/seat/原会话恢复通过。供电端点仍见0/5，沿用户有限RAM授权，非健康供电性能
保证；虚拟输入不含USB/libinput、Host hover或photon，未测VRAM/带宽/纯GPU时间。
正式桌面/原项目/备份未替换。完整报告、方案、原始失败与最终证据在
`/home/ss/build/prism/validation/wm-refinement-20261015/REPORT.txt`、
`MEASUREMENTS.json`、`FINAL_CHECK.json`、`final/captured`和`diagnostic/captured`。
本段为目标后Markdown补记；另核所有非Markdown文件和构建记录不变，测试绑定
`e38c3ca`，不冒称文档补记后的新构建/新目标测试。

## 13. 局部 Capture / Blur / Material 实现与验证（2026-10-15）

保存 `wm-roi-baseline-20261015` → `93fe1f0`，沿用此前已验证的 `e38c3ca` 运行时。
`df8589a` 实现四阶段局部更新与覆盖计数；`81a8230` 补足两轴采样保护；
`c31eb00` 增加测试差异输出；最终 `93b0a9a` 修正 Capture 裁剪插值。
Host、应用及其他运行时文件保持相同；不改变模糊半径、采样数、半分辨率或协议版本。

只对可信损伤、几何/样式/映射/资源稳定的有效 blur Paint 启用：Material M≤目标25%，
逆推 Capture/H/V/M 覆盖总量≤全量50%。沿用 `ceil(radius)+16` 损伤保护，Material
半尺寸采样保护2 texel，Blur每轴保护8 texel加实际kernel支持。完整viewport/UV下仅
scissor限制写入；每轮重新Capture所需C，不能把上轮纵Blur覆写后的source当原始背景。
首次、映射/资源等变化、历史缺口与失败恢复仍full；所有pass成功才推进有效history。
新增 `partial_regions/capture_pixels/blur_pixels/material_pixels` 是提交目标覆盖，
不代表含overdraw的GPU工作、复制字节、实际带宽或纯GPU时间。

首轮相关选择14/15，新增GPU像素检查失败；独立定位为连续更新后11个像素相差1色阶。
wlroots clip会重建顶点并改变插值舍入，Capture改scissor保留原几何后，严格逐像素
检查通过，未放宽容差。最终GCC14 ARM64完整265 ELF，相关 **15/15**，包括奇偶尺寸、
半径4/24、连续/边缘更新、叠层contour、scale、缓存命中和四提交阶段失败后的full恢复。
风格/行数/diff通过；不是全仓库历史CTest，也不自动关闭历史SIGILL等未结事项。

实体DRM/V3D、同Host/应用，六轮生产 baseline→new→baseline：

- Glass三段鼠标WM CPU合计580/590/590ms，无明显改善。Material重建6/2/2次，定时
  更新落入时间窗不同，不能把次数差异归给ROI。新WM两次重建均局部，完整Material
  754,944像素→提交47,436（少93.72%）；Capture23,894，两个Blur30,520。
  同一对670×948和1932×62目标完整四阶段1,321,152→101,850（少92.29%），
  这是覆盖工作量，不是整体性能加速比例。
- 三段最大整数事件age：20/21/1、9/1/1、6/1/1ms；新WM未稳定优于回夹基线。
  输出buffer commit总数705/716/715，新WM只有117次client buffer commit；数量
  差不能直接证明输出冗余。端点吞吐约51.2–53.0Hz含准备/排空，不是动画或光标FPS。
- Square Light Notepad warm10 WM CPU510/520/500ms，总时长6.337/6.354/6.164s，
  输出present130/128/130；结束时滚动Frame wall P95为21.209/21.404/16.957ms，
  仍含cold/warmup。三轮Capture/Blur均0、Material均30，不在本次blur ROI收益范围。

独立计时版trace18,607/11,669行，零drop/clock/context错误。诊断warm10 CPU580ms，
生产520ms，计时扰动须单独看。第二段精确输入最大12.046ms，重叠frame外EffectsUpdate
18.966wall/3.382CPUms；其四次Blur实际glFlush累计16.100wall/0.511CPUms，局部
计算后仍有等待。第一段最大10.080ms则重叠普通Frame13.017wall/12.983CPUms，
SceneBuild内glFlush12.237wall/12.201CPUms，是独立的驱动CPU尖峰，不能归给Blur。
warm10投影209次Allocate、实际新分配0，CPU1.595ms；SceneOutputCommit
293.520wall/184.205CPUms，其中SceneBuild235.057/125.842，最后OutputCommit
56.817/56.259。嵌套项不能相加，glFlush时间不是pureGPU时间。

**下一步WM优先级**：先诊断needs_frame来源、damage ring/pending state与
UpdateSceneGraph变化，区分硬件光标/回调提交和必要场景绘制，证明语义保持后才减少
空更新；再用有界异步GPU query（只读available、disjoint丢弃、不glFinish/阻塞）区分
GPU执行、资源依赖与驱动CPU/抢占，证据支持后才调整pass组织；然后研究Square投影
Group/Project和SceneBuild的重复工作。不要直接删flush、扩大缓存/线程，或继续缩小
halo。局部Blur维持当前保守范围，整体CPU与输入长尾仍未解决。

15项、六轮生产和两轮诊断完成，2880输入完整；载荷/指定DSO/字体、回收及物理会话
恢复通过。沿用户有限RAM授权，生产端点有5→0及0→0，诊断0→5及5→0，非健康供电
性能保证；虚拟输入不含USB/libinput、Host hover完成或photon，未测纯GPU/VRAM/带宽。
正式桌面/原项目/备份未替换。仅回收本轮已归档、逐文件核对且无进程引用的已结束
Pi临时RAM部署；不降低128MiB容量余量。所有WSL构建、失败与最终证据保留。
详见 `/home/ss/build/prism/validation/wm-roi-20261015/REPORT.txt`、`MEASUREMENTS.json`、
`FINAL_CHECK.json`、`final/captured`、`diagnostic-final/captured`。
此段为目标后文档补记，测试绑定 `93b0a9a`；单独核其他文件及构建记录不变。

## 14. 硬件光标调度与交换链补绘定位（2026-10-15）

保存 `wm-scheduling-baseline-20261015` → `9dd425e`，生产仍为已验证的 `93b0a9a`。
本轮只在仓库外诊断镜像增加调度、scene gate/构建前后、output state与damage ring
rotate观察；没有修改生产行为或重编生产构建。当前265 ELF和Host/应用保持不变。

首轮三段720鼠标输入：708次needs_frame由false变true，其中606次源于硬件光标移动，
102次其他ScheduleFrame。目标一致哈希的wlroots ELF中，光标路径调用返回偏移
`0x7739c`与trace匹配，720次移动均hardware cursor、software locks=0。
707次scene commit中605帧满足观测候选条件：pending damage与ring.current皆空、
needs_frame为真、无动画/本帧材质更新、硬件光标无软件锁。UpdateSceneGraph前后
损伤及标志均不变；593候选帧最初由光标触发，12帧来自其他调度，不能只按零damage
直接启用快路。候选SceneBuild169.360wall/145.006CPUms，最后OutputCommit仍有
109.179CPUms，后者不能算可省。145.006ms是诊断候选构建成本上界，尚未扣除更严格
生产门槛及复用管理成本，不是已经实现的收益。

补充damage诊断：714次scene commit中616候选帧全部进入rotate_buffer，调用前
ring.current均0、轮换两个buffer；93帧却返回非空历史修复区域，共8,365,326像素，
另523帧修复区域为空。候选帧393次DriverDraw、SceneBuild151.209CPUms。
这明确区分了“无新增场景损伤”和“所选旧buffer不需要补绘”：不能清空damage ring
来省绘制，应考虑复用最新完整合成结果，避免轮换到旧buffer。

**首选实施方案：严格限定的硬件光标帧复用上次合成buffer，仍正常page-flip。**

1. 按output持有至多一个成功scene/output提交的compositor-owned buffer引用和有效性
   key，使用lock/unlock，无CPU像素复制。沿用现有GPU/DRM同步，不加glFinish。
2. 首版限定DRM compose、hardware cursor、无software lock；正常执行准备/场景更新
   后再检查pending damage和ring.current皆空、无动画/材质更新、输出配置及缓存仍有效。
3. 记录需求来源和客户端commit revision；只接受已确认的光标需求。任何surface commit
   （包括callback-only/nonvisual/presentation请求）、unknown需求或其他输出状态变化
   保守回退。首版允许全局revision保守失效，不先追求最大命中率。
4. 快路以缓存buffer和空output damage构造state，正常调用output commit，保留
   page-flip、frame_done和提交后状态机；只跳过scene build、swapchain acquire、damage
   rotate与GLES pass，不手工改ring。真实damage出现时仍走完整scene路径。
5. renderer/output销毁、模式/尺寸/scale/transform/格式/色彩变化、session停用、
   scanout切换、提交失败全部失效释放；失败不推进缓存，恢复有界，不忙循环。
6. 验收覆盖缓存生命周期、旧buffer历史、hover真实更新、callback/presentation、
   动画/弹窗/Blur、输出变更/多输出/VT与软件光标回退；验证同buffer重提实际支持和
   page-flip完成，再做生产baseline→new→baseline对照。输出提交仍应存在，统计需
   区分scene render和output present，不能把少绘制说成更高动画FPS。

不直接采用“空state光标提交”：所保留0.18.2上游DRM源码对无BUFFER的非modeset提交
使用blocking，带buffer保留nonblock路径。上游源码不等于目标发行版逐字证明；实际
后端支持与失败恢复仍须目标验收。这是设计约束，不是本轮已测试了复用快路。

次优先级是外部有界异步GPU query，按Capture/H/V/Material/Scene区分，只读available、
disjoint丢弃、不阻塞、不逐帧IO，并与无query/生产版对照。wlroots render timer包含
CPU和队列成分，不能直接称纯shader时间。本轮未加GPU query，前轮Blur提交等待仍未
闭合，不直接删flush或加线程/完整背景缓存。必要动画帧的Group/Project与SceneBuild
另查；本轮warm10投影205次Allocate、实际新分配0，CPU1.472ms，继续保留现有池。

第一轮调度/开合及第二轮damage trace分别26,792/18,305/28,012行，零drop/clock/context
错误。生产输入前后WM CPU580/590ms，计时版680ms，扰动显著；不拿诊断极值当优化
成果。共五会话、2880测量输入完整；载荷/指定DSO/字体与进程/物理会话恢复通过。
生产代码未改，未重跑全部历史CTest；风格检查通过。供电仍见5及0，沿用户有限RAM
授权，不称健康供电性能保证；未测USB/libinput、Host hover完成、photon或纯GPU时间。
仅核对WSL归档与/proc无引用后回收已结束临时RAM部署，保留原容量门槛，正式桌面、
原项目、Windows备份未改。基线、报告、诊断源码和证据：
`/home/ss/build/prism/validation/wm-scheduling-20261015/BASELINE.json`、`REPORT.txt`、
`FINAL_CHECK.json`、`scheduling-summary.json`、`damage/damage-summary.json`及两套captured。
本段仅补文档，另核非Markdown文件、原构建manifest及生产ELF未改变。

## 15. 硬件光标帧复用已完成（2026-10-15）

基线 `wm-output-reuse-baseline-20261015` 保留于1436129；生产基线为前轮93b0a9a。
实现先提交0d5043e，再统一构建验证。新增测试初轮在退出时暴露模拟output所有权错误，
654d88d修正测试并补像素保持/场景更新断言，生产实现未变；失败证据完整保留。

`OutputFrameReuse` 仅在DRM、显式Compose策略下保留一个已成功合成的buffer引用。
只有硬件光标移动触发且无新surface提交、无damage/动画/效果更新的帧才尝试复用；
软件光标、未知请求、配置/会话/renderer变化均保守回退。复用仍走原生buffer提交、
page-flip和frame_done，不手工清damage；失败释放缓存并回退一次正常scene提交。
Host和应用保持同一冻结版本。新增状态计数区分候选、成功复用和失败。

| 三段共720次输入 | 基线前 | 优化WM | 基线后 |
| --- | ---: | ---: | ---: |
| WM进程CPU（ms） | 580 | 450 | 600 |
| 正常scene提交 | 708 | 112 | 715 |
| 输出提交/呈现 | 708 | 719 | 715 |
| 复用成功/候选 | — | 607/607 | — |
| 复用失败 | — | 0 | — |

WM CPU较两侧基线降低22.4%–25.0%，正常合成次数减少约84.3%。三轮2160个输入
全部精确匹配、输出discard为0。鼠标事件age最坏值分别为17/1/1、13/3/1、11/2/9ms，
未稳定优于两侧基线；它只到WM处理入口，不含物理USB、客户端响应或屏幕发光延迟。
端点呈现吞吐不能当鼠标/动画FPS。Square warm10 CPU为490/510/490ms，呈现
131/138/130帧，没有证明动画CPU收益；不据此扩大局部Blur范围。

GCC14 ARM64完整266 ELF、相关原生测试16/16、六轮物理DRM对照通过；像素断言、
真实V3D projection/effects/ROI、Wayland dialog/popup与策略门槛通过。载荷256文件、
DSO/字体校验及进程/VT/seat/getty恢复通过。供电仍记录current_flags=0/5，沿用户
既有有限RAM授权执行，不作为健康供电性能、端到端延迟、纯GPU耗时或整体FPS验收。
正式桌面、Pi原项目及Windows备份保留。

此版可保留为WM基线。下一步拆分剩余输入/focus、KMS驱动提交及真实scene帧的CPU，
结合异步GPU计时定位等待；动画需匹配帧数的重复采样。局部Blur继续沿第13节可信damage
和保守fallback范围，不因光标复用收益放宽。详细实现、限制和后续方案见
`/home/ss/build/prism/validation/wm-output-reuse-20261015/REPORT.txt`；完整身份、轮次结果和
哈希见同目录`FINAL_CHECK.json`，逐段数据见`final/summary.json`。

## 16. 剩余输入、KMS与真实合成拆分（2026-10-15）

沿用654d88d已验证生产基线，本轮只构建仓库外计时镜像，未改生产优化行为。
六个有限RAM物理DRM会话、2880个虚拟输入精确匹配；四trace分别29476/30744/
31684/30492行，零丢失。载荷/DSO/字体、进程及VT/seat/getty恢复通过。

三段720输入中，诊断主线程PointerAbsolute CPU82.095ms（wall均值0.116ms/事件），
其中Focus CPU24.248ms；711次atomic CPU106.143ms、wall107.138ms，均为
NONBLOCK|PAGE_FLIP_EVENT。真实SceneBuildState117次CPU117.937ms。各范围存在
嵌套，不能相加。生产前后CPU450/450ms、诊断580ms，计时扰动约29%；独占scope
覆盖413.414ms，剩余进程CPU未归因，不能算给Host。提交到呈现约17ms不是atomic阻塞。

动画warm10的SceneBuildState为379.330wall/134.878CPUms。其中70次
V3D_SUBMIT_TFU热点累计234.550wall/8.418CPUms、最大24.772ms。关闭异步timer后
仍复现253.403ms热点；27个记录到的WM分配buffer全部LINEAR。精确buffer/inode和
TextureUse关联到一个1900×908的WM材质目标，其80次TFU累计122.244ms；未关联的
143.270ms仍保留为未知，不能全部归给同一目标。原生scene timer包含CPU阶段与GPU
完成尾部，不是纯GPU耗时，warm10仅16个有效抽样。

**实施方案：**第一阶段将WM离屏材质/投影allocator与KMS输出allocator分开，按渲染
设备与能力选择真实的render+sample modifier，验证FBO和采样后使用，失败回退当前
分配路径；保持现有池预算、buffer引用/设备生命周期和像素语义。第二阶段为材质目标
增加有限存储复用，初始8个空闲槽/32MiB空闲预算，纳入WM总预算，LRU淘汰并重新建立
valid/damage历史；warm10另有10次材质CREATE_DUMB约24.445ms wall可优化。
两阶段分别提交后统一验证像素、资源生命周期/失败回退及生产A/B/A性能，不能靠少画帧
宣称改善。具体allocator公共接口、修改点、边界和验收步骤见完整报告。

输入/KMS策略及局部Blur范围当前保留。光标move只更新pending状态，不能任意省略
后续提交；Square无Blur也复现TFU热点，优先处理离屏buffer布局。供电仍见0/5，沿
用户既有有限RAM授权，非健康供电、端到端延迟、整体FPS或纯GPU验收。

报告：`/home/ss/build/prism/validation/wm-remaining-20261015/REPORT.txt`。
身份/校验：同目录`FINAL_CHECK.json`。分项：`detail-summary.json`、
`remaining-summary.json`及`buffers/buffer-summary.json`。正式构建、Host和桌面保持。

## 17. 离屏分配与材质存储复用（2026-10-15）

基线标签`wm-offscreen-baseline-20261015`保存f312638文档头及654d88d生产运行时。
先提交`fe24c25`离屏allocator，再提交`da8892b`材质存储池，`fc6fcc5`修正公共接口与
空allocator边界并让原有GPU像素测试接入新路径，随后统一验证。

KMS allocator保持；材质/投影改用renderer DRM设备，GBM仅请求RENDERING和显式
非线性采样modifier，核对实际modifier并验证render/sample导入，失败回退原allocator。
BO共享持有GBM设备，消费者可跨allocator销毁存活。材质只回收消费者锁已释放的存储，
精确匹配尺寸/格式/modifier，每次重新清空，不复用旧valid/damage历史。空闲上限
8槽/32MiB逻辑bytes，投影逻辑预算相应从256降到224MiB；不是进程RSS/实际显存上限。
renderer lost/destroy和allocator destroy使存储池失效。

GCC14完整267 ELF、相关Pi回归17/17通过；固定Host/apps仅替换WM，六轮生产A/B/A及
两轮外置诊断完成，2880输入完整，两trace 37934/30516行零丢失，载荷/系统库/字体、
进程与VT/seat/getty恢复通过。原始失败构建及后续完整成功证据均保留。

warm10生产WM CPU为500/450/500ms，耗时6.201/5.809/6.192s，呈现140/187/139帧，
丢弃0。材质均30次、36,741,440像素，新分配10/0/10次；收益并非少画帧。
输入三段合计CPU440/390/420ms，事件age最大11/4/13ms，各段p99均不超过1ms。
这是脚本负载及WM内部年龄，不是持续桌面FPS或鼠标到光子的端到端延迟。

诊断实际记录11个UIF离屏buffer和3个LINEAR光标/输出buffer。与前轮关闭timer的
诊断相比，warm TFU 560次/270.281ms wall变为0；材质CREATE_DUMB 10变为0，
EffectAllocate wall37.418降至5.487ms。SceneBuildState从130增至178次，累计wall
398.903降至325.736ms。但等待部分转移到`V3D_SUBMIT_CL`：scene flush下30次累计
205.783wall/7.689CPUms，最大16.620ms；atomic最大0.937ms。不能将TFU减少全部当
净收益，也不能将ioctl wall当纯GPU时间。诊断warm CPU600ms，生产450ms，仍有扰动。

下一步保留本基线，关联CL的sync/BO依赖与输出buffer/page-flip归属，区分scanout等待、
渲染依赖和队列负载后，再选择输出布局协商、有界缓冲或减少scene重绘；不能直接关闭
线性输出兼容或添加全屏blit。当前输入/KMS策略、Host及局部Blur范围保持。
供电0/5沿用户既有有限RAM授权记录；未宣称健康供电下复现，未关闭历史无关SDK问题。

完整报告：`/home/ss/build/prism/validation/wm-offscreen-20261015/REPORT.txt`；
校验：同目录`FINAL_CHECK.json`，生产`summary.json`与`diagnostic/comparison.json`。

## 18. CL长提交定位到runtime-PM唤醒（2026-10-15）

保留fc6fcc5生产基线与完整267 ELF，仅扩展仓库外诊断。六轮物理DRM会话、2160输入
完整，cost/input trace为38898/30557行，零丢失。独立tracefs实例记录WM休眠栈、
V3D/fence/runtime-PM事件，四CPU均无overrun/drop，实例移除且全局配置原样恢复。
生产warm前后CPU470/470ms、诊断650ms；输入390/390ms、诊断520ms，不能忽略扰动。

507次warm CL中12次超过1ms，均在Scene flush，累计140.014wall/6.819CPUms，
最大13.467ms。12次内核栈全部经过`v3d_job_init → rpm_resume → genpd_runtime_resume
→ bcm2835_asb_power_on → rpi_firmware_property_list → wait_for_completion_timeout`。
对应RPM_RESUMING到ACTIVE累计138.290ms，占慢调用98.77%，定位到同步GPU唤醒。
只读确认V3D `control=auto`、`autosuspend_delay_ms=50`。这是runtime-PM机制定位，
并未证明其由另行记录的欠压告警导致，也未修改设备电源策略。

CL完整BO列表与PRIME inode关联12/12通过；目标是两个LINEAR输出buffer，均不同于
最新呈现buffer。in_sync_rcl/out_sync同为1并不代表主线程在等待这个sync；实际栈为
固件电源/时钟操作。atomic最大0.875ms，不能把本批慢调用归于交换链或KMS提交。
WAIT_BO仍有68.638wall/19.753CPUms、最大6.704ms，待压低PM噪声后按buffer/fence细分。

**历史建议（已撤回，当前方案见第19节）：**先增加验证控制器，保持生产WM与`control=auto`，做50→250→50ms
可回滚对照，必要时试500ms；独立超时恢复、设备发现与参数读回必备。测相同负载、
不同间隔突发交互及长空闲首帧，同时记录runtime驻留时间/温度和输入/呈现尾延迟。
250/500尚未验证，长空闲首次唤醒不会因延长grace自动消失，不用假重绘维持GPU唤醒。
通过后把可配置策略放入Pi部署helper/unit，不让WM输入/渲染线程写sysfs；再细分剩余
WAIT_BO，证据支持时才调整缓冲或输出布局。Host、Blur及输入/KMS当前保持。

报告：`/home/ss/build/prism/validation/wm-cl-20261015/REPORT.txt`；同目录
`FINAL_CHECK.json`、`cl-summary.json`、`correlation.json`、`buffer-correlation.json`。
阶段部署曾因RAM不足拒绝；已归档核验上一轮8个结束会话运行目录1160文件并检查无
引用后回收，未降低门槛。原始证据与生产构建保持，未关闭历史无关SDK/native问题。

## 19. WM跨平台渲染开销与实施方案（2026-10-15）

保存标签`wm-portable-analysis-baseline-20261015`指向b9e6ab6；生产仍为fc6fcc5、
完整267 ELF。Pi只承担验证，第18节的PM机制结论保留，但其Pi策略调整建议不再作为
项目优化计划。本轮没有修改生产源码、系统电源策略、Host、输入/KMS或局部Blur。

四轮物理DRM会话通过，720输入完整。生产warm10 CPU480/490ms、呈现192/192帧，
诊断CPU680ms、呈现191帧，存在明显探针扰动。两用户trace与内核trace无丢失，
会话/tracefs恢复通过。输入诊断三段age p99为5/1/1ms，不是鼠标到光子的延迟。

**已确认的工作量：**Group缓存150/220命中，220次成功Project无完全相同输入，
因此不优先新增重复结果缓存。父窗口141次Project全是正向轴对齐二维变换，累计
236,703,760逻辑像素，占全部Project的93.21%；85.770ms wall/65.480ms CPU。
Dialog为79次、17,237,882像素，仅10次轴对齐。WM此时有Group、Project、最终
scene多级渲染，并非只合成一次客户端buffer；这是中间GPU渲染机会，不是已测出的
CPU memcpy热点。逻辑像素不等于实际显存带宽或GPU耗时。

Scene中540次纹理提交含240次alpha零/PREMULTIPLIED绘制，累计13.740ms CPU，
其内部没有WAIT_BO。Restore在200次转换中累计增加177,211,910中间damage面积，
但尚未扣除真实新旧投影边界与内容更新的必要覆盖，不能宣称全部可省。
19次慢CL累计225.541ms，其中RPM resume221.253ms；全部有固件等待栈，18次仅见
该类休眠栈。目标BO关联19/19且非最新呈现buffer。atomic最大0.536ms；WAIT_BO
98.696wall/20.781CPUms按Group/Project/scene调用路径拆分，仍非纯GPU时间。

**建议实施顺序：**

1. 为可准确表达的二维变换直接呈现Group纹理，省去中间Project目标。保留Group，
   避免重叠叶节点单独透明混合改变画面。小数坐标、裁剪、透明边缘、采样和输出变换
   必须通过像素验证；不能只round位置/尺寸。不可表达、透视或失败时走原路径。
   本样本141次父窗口pass是机会范围，不是已验证全部可省或已有性能收益。
2. 在保持逻辑场景参与的前提下省alpha零/PREMULTIPLIED绘制。窄实现需要通用
   wlroots scene补丁，保留output_sample/frame及输出归属，排除blend NONE；
   若不采用维护依赖补丁的路线，则延后到Prism渲染列表抽象，不用私有结构或全局
   GL包装器代替，也不直接disable客户端节点。
3. 将Capture/EffectsUpdate所需逻辑状态与可见scene切换分开，避免每帧Restore/Hide。
   先比较实际最终damage与必要区域，证明收益；保留真实内容损伤、投影旧新边界、
   Blur/阴影扩张、buffer-age历史、销毁及动画结束恢复，不能直接屏蔽damage。

后续可研究Group局部修复及Capture元数据复用，但需补内容damage、存储有效区和
分配热点证据。当前不调整Blur范围。实现阶段每项独立commit，随后统一像素、生命周期、
失败回退、完整交叉构建与Pi生产A/B/A验证；计时版单独归因，电源策略固定。
跨平台分支按几何/能力判断，不按Pi型号；其他x86/ARM物理性能尚未验证。

完整可实施边界、文件及验收清单：
`/home/ss/build/prism/validation/wm-portable-20261015/REPORT.txt`。
同目录`FINAL_CHECK.json`、`work-summary.json`、`remaining-summary.json`、
`summary.json`及原始trace保留。供电记录0x50000沿既有有限测试授权，不称健康供电
验收；本轮未重新运行上一轮17项回归，也不关闭历史无关SDK/native问题。

## 20. P1/P2/P3实现与统一验收（2026-10-15）

基线`wm-portable-implementation-baseline-20261015`保存4192407文档头和fc6fcc5生产。
6e1253f、633a2a9、c762cfc分别实现P1/P2/P3，再统一测试；最终生产6cade3c。

P1保留Group，在可表达的正向轴对齐变换下，用像素中心覆盖和浮点crop直接呈现源纹理。
透视、半像素边界附近、空目标及越界crop回退Project。首轮真实GPU触发wlroots源框
必须位于纹理内的断言；ecd02b8收紧条件，没有靠裁剪改变采样。小尺寸60候选中15组
直接路径整幅像素比较通过、45组回退；这是测试比例，生产命中率尚未测出。

P2维护wlroots 0.18.2 scene补丁，仅省alpha=0且PREMULTIPLIED纹理导入/绘制，保留
output_sample/frame及输出归属，不跳过blend NONE。`tools/build-wlroots.sh`固定源
SHA并构建；两份对照库源码仅该补丁不同，编译功能宏与sysroot一致。3464f54增加
可选`PRISM_WLROOTS_RUNTIME_LIBRARY`，仅WM用相对RUNPATH加载私有lib/prism/wm库，
依赖许可证随安装提供。系统库未替换；不启用私有库仍可运行，但没有P2收益。

P3从保存的enabled/opacity逻辑状态Capture，纯动画帧不再Restore/Hide。真实
Effects更新仍Restore，保留背景采样；未宣称完整改造Effects遍历。6cade3c补齐移出
投影树但未销毁叶节点的状态归还。内容/材质key、失败恢复和销毁监听仍有效。

最终完整268 ELF哈希通过，Pi相关17/17通过。额外独立探针将源扩至1903×903、画布
2048×1152，另15组直接路径整幅像素误差<=2/255、45组回退，6.489s完成。覆盖callback、
presentation、重叠透明、更新、失败提交、reparent、资源回退、Freeze/reopen与renderer
loss。初始失败、网络中断和修复日志保留；未把历史测试冒充本轮结果。

生产固定Host/apps，八轮物理DRM、2160输入及进程/VT/载荷/系统库恢复通过。实际maps
确认每轮选择的wlroots。以下warm10均为生产二进制，无诊断探针：

| 配置 | WM CPU | 耗时 | 呈现帧 |
| --- | ---: | ---: | ---: |
| 基线+同源未补丁库 A1 | 540ms | 6.018s | 171 |
| 优化+补丁库 B | 510ms | 6.063s | 197 |
| 基线+同源未补丁库 A2 | 470ms | 5.770s | 192 |
| 基线+Pi系统库 | 480ms | 5.845s | 192 |
| 优化+同源未补丁库 | 470ms | 5.924s | 192 |

**未建立整体性能收益。**B落在基线波动内，耗时未改善；额外两轮不构成独立补丁收益
或回退的统计证明。输入CPU380/390/370ms，各段age p99<=1ms，最坏3/2/1ms，未稳定
改善。这不是鼠标到光子延迟；突发负载呈现数/耗时不是持续FPS，discarded=0不等于
没有错过刷新。滚动frame/commit统计含阻塞，不是线程CPU或纯GPU时间。

建议保留本轮功能候选和旧性能基线，下一阶段优先分析Host的事件到buffer提交链路。
当前负载继续扩大WM改动的边际收益可能变小，尚不能断言跨平台WM达到极限。P2保持
可选私有依赖；局部Blur、Host、输入/KMS及auto/50ms电源策略均未改。供电仍0/5波动，
沿既有有限RAM授权；未完成健康供电、x86/其他ARM或新内核trace验收。

完整报告：`/home/ss/build/prism/validation/wm-portable-opt-20261015/REPORT.txt`；
同目录`FINAL_CHECK.json`、`BUILD_CHECK.json`、`summary.json`、`dependency-proof.json`、
`install-check.json`及`large-pixels/`提供身份、明细与大尺寸像素证据。

## 21. 外部 wlroots 与 WM 基线定稿（2026-10-15）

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
