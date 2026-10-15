# 主题动效、版本边界与常见陷阱

适用日期：2026-10-14。目标是仅凭这份 skill 和匹配版本的 SDK/Host 编写应用，源码
链接用于维护和深入审计，不是完成普通 UI 的前置阅读要求。

## 1. 先声明所需能力

| 能力 | 当前可依赖的范围 |
| --- | --- |
| 已部署 v19 | Interface v2、typed bindings、Host 业务 work、主题 schema 3、命名 Transition、InteractionTarget/Visual/.state、鼠标手势 |
| 系统空间运动 | 单输出单窗全屏、普通 BSP 组沉浸往返、窗口控制面板开合；由 WM 执行 |
| 工作区新增文本能力 | TextField/TextArea、typed edit/close 回调及 document/save 等新图标；需要匹配此次源码构建，不能假定 v19 已包含 |
| 当前源码的布局 | min/maxViewport尺寸条件及纵向ScrollView已有；业务viewport binding与任意虚拟列表不能据此推断 |
| Tooltip（6b1源码） | 独立只读Kind；根末尾、固定唯一action锚点、显式宽高、最多256 UTF-8字节；依赖本步匹配Host/SDK，已安装v26不包含 |
| Owner任务业务与采用 | TaskSession、真实输入快照采用与终态退休继续有效；呈现诊断不授予业务、输入或系统权限 |
| 标准任务独立dialog（当前源码） | 同一Host/Scene/render worker导出独立surface；稳定native token、刷新输入epoch、首个子像素采用后撤下root面板；不支持时root静态呈现 |
| 任务窗口开合（当前源码） | WM消费typed主题时序/姿态，按真实父子/modal关系投影最新buffer；首轮单输出、output scale=1，资源不支持时Native；目标验证进行中 |
| 系统会话确认 | 6b1只有typed关联核心；CurrentSessionConfirmationAvailability始终Unavailable，无普通模块ABI入口、真实WM session barrier或结束会话执行器 |
| 尚不能假定存在 | 自动无障碍名称、任意通用modal、完整IME/系统剪贴板、声明式spring/keyframes、任意组件自动入场退场、多输出或高密度任务窗口投影、当前目标性能/视觉验收 |

验证记录必须绑定实际构建身份与 theme/motion 依赖；首次 Release 前不增加兼容版本层。当前源码已移除 Interface 的作者 version 参数；旧运行包需配套更新 Host。
Interface 声明加载图，不能证明运行环境包含所需控件。C ABI 尾字段用 struct_size 和
非空函数指针检查；DSL 未知组件在准备期失败，不会被 C ABI 能力检查自动修复。

Tooltip使用前读[契约](../../../TOOLTIP_CONTRACT.md)，在包的DSL兼容性中明确要求本步
Host/SDK；不要因为旧Host支持反馈尾字段就向它发送Tooltip声明。反馈API不模拟提示，
Tooltip也不承担权限、保存失败恢复或确认任务。系统会话确认边界见
[关联契约](../../../SESSION_CONFIRMATION_CONTRACT.md)：Ready仅记录匹配平台回执，
ConfirmedIntent是意图receipt，不是终止授权、安全判定或已经结束会话。

## 2. 主题、动效、业务的所有权

- 主题提供颜色、材料、字号和尺寸；light/dark 与材料独立。
- MotionSet 提供语义名对应的时长和缓动。应用引用语义，不读取/修改系统 motion 文件。
- 业务只发布目标状态。UI 所有者按单调时间计算动画；渲染消费已准备的帧，不靠业务
  schedule_tick 每帧推值。迟到帧直接取当前时刻的样本，动画时长不依赖帧数。
- WM 负责系统窗口空间运动。应用不能借 `window.geometry` 名称改变 BSP，也不能
  在自己根节点缩放一遍来配合 WM 全屏，造成两套相互冲突的几何动画。

当前系统 motion 包：prism 空间 240ms/反馈 120ms；subtle 160ms/90ms；instant 0ms。
它们是可替换配置，不是引擎里的固定 ID 分支，也不是操作系统级减弱动效偏好 API。
Preferences 暂无独立 motion 选择器。应用作者不要要求用户手工改系统文件才能正常启动。

| 语义名 | 合理用途 | 边界 |
| --- | --- | --- |
| control.feedback | 悬停、按下、键盘焦点的轻反馈 | 首选，避免每个按钮独立定义曲线 |
| panel.visibility | 适用属性上的内容显隐反馈；系统控制面板开合 | 不会自动监听组件 mount/unmount 或延迟 visible=false |
| window.geometry | 系统单窗全屏/恢复 | 普通业务无布局权限 |
| group.geometry | 系统组沉浸过渡 | 普通业务无组控制权限 |
| task.open / task.close | WM窗口呈现适配使用的开合时序，配合typed TaskMotionGeometry姿态 | 普通region或组件mount/unmount不自动接入，不提供模态、布局或业务权限 |

命名引用缺失会导致 Scene 准备或主题事务失败，不能暗中回退另一曲线。跨自定义主题
交付时把所需名称列入契约；有意使用独立时长可以采用旧字面量形式，但应说明为什么
不跟随系统。一次 transition 不能同时写 motion 与 durationMs/easing。
窗口开合由WM消费已编译的task.open/task.close及typed TaskMotionGeometry参数；WM不解析
客户端DSL，也不按app_id、标题或控件名分类。缺少所需窗口呈现能力时使用Native，
不改变Scene通用命名Transition缺项即失败的规则，不新增历史版本兼容层。
本轮资源时序为Prism开180/关140ms，Subtle开120/关100ms，Instant均为0；它们由
主题提供，不是业务等待期限。业务结果和输入退休不能等待duration，输入开放依据
实际采用/成功输出提交。源码接入不证明正式桌面已部署、目标性能或视觉已获验收。

## 3. 推荐动效幅度与实现方法

这些是界面推荐值，不是新增 schema 属性：

| 情况 | 建议表现 | 实现 |
| --- | --- | --- |
| hover | 背景轻变，或图标缩放到 1.04 | Visual + .state + control.feedback |
| press | 图标缩放到 0.96 | 与 hover 使用同一属性，由状态优先级决策 |
| 键盘焦点 | 独立颜色/轮廓，持续可辨认 | focusVisible 使用与 press 不冲突的属性 |
| 选中 | 4px 横线或清晰背景 | bool binding + visible，保留指示槽尺寸 |
| 任务进行中 | 静态状态图标/真实进度，必要时轻过渡 | 有真实数据才发布 value，不伪造循环 |
| 结果更新 | 保留布局，局部状态变化 | 字符串替换不自动成为数字滚动或文字交叉淡化 |
| 控件说明 | 稳定的小型只读提示，不挤动正文 | 使用Tooltip生命周期与主题样式；不加业务固定tick或自行延迟删除 |

完整可用的固定目标示例见 [compact-library.prism](../assets/examples/compact-library.prism)。
其外层 InteractionTarget 32×32 永远不缩小，内部 Visual 18×18 变化；foreground
处理焦点，scaleX/Y 处理 hover/press，避免状态竞争。

Visual 可动画 opacity、translateX/Y、scaleX/Y、background；指定绘制节点可以动画
foreground，Progress 可动画 value。width/height/padding/spacing/font、材料、blur、
shadow、资源 source、visible 不是当前通用 Transition 目标。Visual 不是交互容器，
里面不能放 action、InteractionTarget、Slot、material、backdropBlur 或 inputShape。

visible=false 会立即退出布局、绘制和命中；opacity=0 不会自动禁用外层点击区。
不能写一个 opacity transition 就声称有可靠退出动画。需要真实退场生命周期时应设计
通用呈现完成/输入撤销接口，不能在业务中硬等120ms再删界面。标准provider仍按
[任务生命周期](../../../OWNER_TASK_PRESENTATION_CONTRACT.md)中的业务/输入规则，
在完成或取消时退休输入、收回活provider并交付结果；结果不等待WM退出动画。
Preparing由匹配的真实输入快照采用推进Ready；Ready不等于窗口已稳定或已由
compositor呈现。OwnerTaskPresentation只用于诊断，普通region不会自动隐藏或导出。

### 当前任务窗口路径

同一个Host保留唯一Scene、业务模块和render worker，把标准Confirmation/File面板
导出到借用父Wayland connection的独立dialog target。dialog有独立configure、buffer、
input、frame与presentation反馈；通过真实父子/modal关系加入WM，不进入父窗口BSP
分割。不能借Popup/Menu冒充dialog，也不另建前端进程、Scene或业务实例。
首个子像素真实采用前保留root面板；采用后才排除root副本。背景效果还需等待root
清除旧面板的真实像素屏障，不能以创建target或收到configure代替这些采用证据。

同一模态生命周期使用稳定native surface token。目录/状态刷新推进输入epoch，拒绝
旧输入描述，保留已显示的子像素并重新采用新输入快照，不重开dialog、不重播WM开合。
同尺寸activation configure也不撤销已提交内容。实际几何、资源或生命周期变化仍须
重新校验；业务不得保存过期action、输入快照或token来绕过采用门禁。

WM按绝对单调时间求值，从最近成功输出提交的姿态重定向；父窗口与dialog始终使用
最新已提交buffer，纯窗口变换只调度WM输出，不要求客户端每帧重绘或改configure。
退出时若dialog已unmap，仅退出视觉保留最后有效GPU内容，不保留输入或业务请求。
运动中禁止控件激活，稳定并成功输出后开放；父窗口在模态期间仍受输入约束。
资源失败成对退回Native后，等一次实际成功的Native输出提交再恢复普通输入；修饰键
状态继续同步。测试应查询真实呈现/输入门禁，不能睡够duration就假定可以操作。

WM关闭焦点dialog会取消该任务并恢复父窗口，不是再次调用父窗口关闭回调。
涉及编辑器的关闭流程必须验证取消后草稿仍在，再等待父窗口实际恢复输入后重新关闭。
点击模态父窗口只把焦点交给对应dialog，不应激活父控件；鼠标拖动与按钮序列归属
由WM维护，应用不得合成press/release或伪造输入serial来取得焦点。

首轮独立导出保持源布局尺寸、scale=1，WM投影仅单输出且output scale=1；每目标
最多4,194,304像素、最大边4096。超限、所需能力缺失或组内准备失败时使用Native；
Host无法独立导出时保留root静态面板。两种降级均不重新启用客户端任务窗口投影。
这些是当前能力限制，不是物理VRAM硬上限。WM包含组内容合成、透视与scene合成，
原scene还可能产生alpha0 draw；不能据此承诺两次draw、零额外目标或稳定60FPS。
完整边界见[WM surface呈现](../../../WM_SURFACE_PRESENTATION.md)。

旧任务专用TaskMotionTimeline、TaskPaint、reveal与FramePacket.task_motion开合链已
撤出生产构建/安装；旧[开合](../../../OWNER_TASK_MOTION_CONTRACT.md)、
[二维几何](../../../OWNER_TASK_GEOMETRY_CONTRACT.md)及
[客户端投影](../../../OWNER_TASK_PROJECTIVE_CONTRACT.md)说明仅作历史记录，不能复制
为新应用接入入口。通用Scene Transition、子树绘制、局部opacity与投影数学仍有效，
可用于应用内部效果；窗口整体开合由WM执行，避免对同一内容叠加两次窗口运动。
新路径的构建、原生业务、GPU/显示、性能和视觉结论分别绑定本轮构建记录；不得复用
封存客户端逐帧reveal、像素或FPS结果，尚未执行的目标项目不写为通过。

首次组件安装通常直接呈现初值，deferred 完成不自动触发入场。主题切换按既有事务
取消/归位，不把“所有颜色平滑跨主题渐变”当作已实现能力。当前客户端局部动画仍有
Paint/DisplayList/Skia 回放成本，不等同 GPU 保留层合成动画。

## 4. 常见问题与正确处理

| 现象/错误假设 | 处理方式 |
| --- | --- |
| Glass 好看，Light/Square 看不清 | 用语义 token/material；四材质×明暗实际检查，不硬写白字、圆角和白蒙版 |
| 窗口阴影很重、边框像画了两遍 | 根 window，WM 外框负责外阴影；应用只画局部分组层次 |
| 模糊区域过多、移动时成本高 | 根尽量只请求一份背景效果，内容用 card/control；当前每 surface 最多 8 区域不是推荐数量 |
| 缩放按钮后点不中/抖动 | 固定 InteractionTarget，Visual 只负责装饰运动 |
| 隐藏视觉后点击仍生效 | 区分 visible 与 opacity；业务也需拒绝 pending/失效动作，不能仅靠淡色 |
| 任务已Ready但按钮尚不可操作 | 输入快照采用与WM稳定门禁独立；检查当前输入epoch和实际成功输出，不用业务tick或强制enable绕过 |
| 任务窗口没有翻起 | 检查独立dialog采用及WM单输出/scale=1与资源能力；Native或root静态降级不影响业务，不删除材料或重启旧客户端投影凑动画 |
| Text 周围 padding 没效果 | Text 无 padding；用容器负责留白 |
| clip 后以为内容可滚动 | overflow:clip 只裁剪；新 TextArea 的内部滚动也不代表普通 Card 能滚动 |
| 想用 CSS、百分比、字体加粗 | 使用真实属性与布局盒；不发明fontWeight或百分比width，lineHeight按既有文字契约使用 |
| 改主题后应用自己恢复旧色 | 应用不复制全局色表，不用应用级缓存覆盖 Host 新快照 |
| 请求主题后立刻高亮新项 | 等 Current/Applied；Rejected 保留实际旧选择 |
| 图标名拼对意思却报错 | 只用合法名称；业务 binding 更新后也必须合法 |
| Preview 已显示但主功能不能用 | Preview、Master、BackendReady、deferred 就绪分别表达，不假成功 |
| create 首次加载失败 | 不在静态初始化/create 同步读大文件或加载重库；查询/create 有返回后预算检查，当前默认 20ms，不是抢占式超时 |
| 用 tick 驱动按钮动画 | 状态/目标绑定交给动画引擎；tick 只做有需要的业务采样并能停止 |
| work 完成后窗口已关闭 | 使用 Host work 的复制数据、取消与 owner 完成回调；不捕获悬空实例或直接操作 Scene |
| 选中条切换导致布局跳动 | 保留固定高度槽，仅隐藏槽里的条 |
| 中文显示方块 | 检查实际字体覆盖；文本编码有效不能代替字形和 IME 验证 |
| Tooltip不显示 | 检查唯一静态action、根末尾声明、显式尺寸、256字节预算、真实字体/clip及当前任务/菜单；不能缩字或加可点击“更多”绕过只读限制 |
| Esc后说明立刻重开 | 保留框架的候选抑制生命周期，不用业务binding/tick复制；实际离开或焦点目标改变才重新触发 |
| 想用提示替换危险操作文字 | 陌生和风险动作保留短标签，必要说明留在正文；Tooltip不是无障碍名称或权限界面 |
| 应用画出结束会话确认 | 视觉不授予权限；生产会话能力Unavailable，不能用owner任务或任意action获得系统模态/终止授权 |

## 5. 第三方交付验收

1. 仅用 skill、公开 SDK/Host 和指定主题包即可解释每个组件、binding、action；
   不要求另一个开发者通过阅读 Music 源码猜测参数含义。
2. 说明字号、间距与图标/点击范围；关键动作在窄窗和矮窗都存在且能点击。
3. 声明所需材料/token/motion，不依赖 demo 专用 musicAccent/settingsAccent。
4. 检查四材料、明暗、instant；动作结果来自真实业务，快速重复操作和取消能收敛。
5. 将语法/主题校验、布局命中、业务反馈和真实 GPU/显示验收分别报告。字体近似度量
   的布局测试不能证明真实字形不溢出，截图也不能证明点击链路正确。
6. 测试和示例不进入生产包，未实现的能力在交付说明中明确；不安装新包或改当前桌面
   来验证文档示例，除非当前任务已经要求部署。
