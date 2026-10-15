# 任务面板投影呈现契约（Step 7c）

2026-10-14封存说明：本文件保留原客户端任务投影接口、行为与验证记录。
旧任务专用Timeline、TaskPaint、Scene/Builder入口及FramePacket任务运动已撤出生产
构建/安装，源码和原测试见[封存目录](archive/client-task-projection/README.md)。当前
[WM surface呈现](WM_SURFACE_PRESENTATION.md)由同一Host输出独立dialog，再由WM
处理通用父子/模态关系与最新纹理。通用投影数学与应用内部绘制能力仍有效。
下文“当前实现”均指原阶段，不能作为新WM路径的目标、性能或视觉验收。

本规范接续[二维呈现边界](OWNER_TASK_GEOMETRY_CONTRACT.md)。二维配方继续有效；
本步增加真正的平面透视，不把缩放冒充翻起。WM不解析客户端绘制或动效DSL。

## 1. 统一时钟与呈现边界

继续由UI线程使用单调绝对时间计算reveal、角度及矩阵，冻结到FramePacket的DisplayList；
render worker只回放该帧，不重新求值，不增加timer、线程或按帧累加角度。
正文与任务面板仍独立成组，窗口根背景、边框及祖先clip固定；退出使用最后实际采用
的原始任务子树与reveal。资源/环境不支持时沿用即时降级和终值采用规则。

## 2. 通用投影接口

`ProjectiveTransform`保存行优先3×3矩阵；`PushProjectiveTransform`与`PopTransform`
匹配。矩阵按`parent * local`嵌套，局部点映射为：

```
w  = m20*x + m21*y + m22
x' = (m00*x + m01*y + m02) / w
y' = (m10*x + m11*y + m12) / w
```

命令验证要求有限、有界、可逆；不把C++ variant作为IPC。投影接口不引用任务、应用或
Skia类型。独立的点/矩形映射与逆矩阵接口为未来输入逆映射提供数学基础。

安全映射只接受整个矩形四角的w均大于1e-5、且结果有限的正面区域；w跨越/接近0，
背面或不可证明的边界返回失败；命令校验与逆映射另行拒绝奇异矩阵。矩形内w为线性
函数，四角检查覆盖整个矩形。失败不能解释为“没有损伤”。任务生成矩阵时也检查面板
矩形的正面范围，跨越投影平面则即时降级。逆映射检查原矩阵的正面和正反向一致性；单独
取得逆矩阵不代表获得输入授权。

## 3. 绘制、clip与损伤

CPU与GLES共用同一Skia回放和完整3×3矩阵转换。祖先clip先建立，投影在clip内插入；
子树自身的圆角/轮廓clip随投影移动。opacity仍对完整子树合成一次。

损伤同时覆盖旧、新投影的ink与设备AA余量。正面投影可使用四角外包框；无法证明边界
时完整修复。投影外阴影的Skia mask blur没有可靠最大缩放界，首版完整修复，不猜测
模糊半径。非矩形保持变换下的硬矩形clip仍完整修复。透视opacity层使用通用的入组
局部ink与安全投影边界；不逆映已投影的外包框，也不按任务名称或卡片尺寸猜测。
设备AA留白、嵌套变换、未知边界与透视blur的保守回退遵循
[DisplayList透明组边界契约](DISPLAY_LIST_CONTRACT.md)。无法证明时让Skia按当前clip
分配；禁止用过小saveLayer bounds裁掉面板或阴影。损伤回退与layer分配分别判定，
有限layer不等于跨帧内容缓存或自动缩小repair。

## 4. 当前 DSL 与投影契约

当前 MotionSet 不写作者 version。可选 TaskPresentation 一旦声明，必须包含
PanelHidden、OwnerOpen 和 PanelProjection 三个角色：

```prism
MotionSet("prism") {
    Timing("enter", durationMs: 180, easing: "easeOutCubic")
    Timing("exit", durationMs: 140, easing: "easeInCubic")
    Transition("task.open", timing: "enter")
    Transition("task.close", timing: "exit")
    TaskPresentation {
        PanelHidden(translateX: 0, translateY: 14, scale: 0.98,
                    originX: 0.5, originY: 1, opacity: 0)
        OwnerOpen(translateX: 0, translateY: -4, scale: 0.98,
                  originX: 0.5, originY: 0.5, opacity: 0.92)
        PanelProjection(rotateX: 16, distance: 900)
    }
}
```

rotateX以度计，范围[-45,45]；distance为逻辑像素，[256,8192]。从PanelHidden的
rotateX按`angle = hiddenAngle * (1 - reveal)`回到0；distance固定。正角度使底边以上
部分远离观察者，形成上窄下宽的翻起。先绕PanelHidden的origin旋转并透视，再施加
已有二维缩放/平移。Open Terminal为原始二维布局，无透视残留。

Theme 当前输出 schema 5 承载投影 presence 和两个 double；既有 wire codec 的必要
检查保留，不新增协议编号。作者语法只使用当前契约，不按 MotionSet 版本选择规则。
声明的 TaskPresentation 禁止角色缺失、重复及未知参数；instant 使用零时长且不声明几何。

## 5. 输入与验收边界

本步移动面板期间不派发普通控件输入；匹配Open Terminal实际采用后才解锁。正文在
Closing恢复期间沿用独立呈现门禁，到Closed Terminal实际采用后恢复。故不会以旧布局
命中正在翻起的面板。交互投影后续必须绑定实际采用的输入快照、逆映射和clip判断；
本步数学接口不等于已实现交互3D场景图，也不改变BSP布局。

CPU数值/像素、损伤修复、DSL/协议和SDK门禁验证与真实Wayland/V3D及用户视觉验收
分别记录。不得把交叉构建成功或旧版本原生结果写成本版本GPU/视觉/FPS通过。

## 6. 7c1实施与验证记录（2026-10-09）

上述通用投影、主题配方、版本化传输、任务翻起、clip/opacity/damage与数学逆映射
已接入。二维损伤保持原有快速映射；透视才进入正面边界推导。所有自有生产C/C++
满足800行及clang-format 19规范，487个生产文件/208个测试文件检查通过。

WSL GCC14 ARM64全量构建通过，使用清洁固定官方Skia SDK，223个ELF记录哈希。
冻结源码快照`2fb9bf89ba34899a08da7b06813a7bcbf133d0a79b4af70af0111bc8b07f99f7`
在Pi同轮执行相关测试**14/14**。包含新增投影CPU像素、旧/新损伤、时序/DSL/主题
兼容、标准SDK输入门禁及采用来源，以及surfaceless EGL/GLES真实硬件回放。

GPU上下文为Broadcom **V3D 4.2.14.0**；投影夹具195个像素发生变化，完整与局部修复
最大通道差为0，内部分组alpha与CPU一致。此为受控小尺寸夹具，不代表全屏性能或
真实Wayland提交/窗口动效视觉通过。投影外阴影继续完整修复；Glass背景取样来源
继续即时降级，不声称已提供可投影的GPU保留层。

整轮前后24个文件、78,726,102字节校验通过，单项仅校验声明依赖；WSL全量构建在
Pi部署快照冻结后并行运行。Pi供电记录均为0x50000、当前位零，历史位沿用户已有
继续运行授权明确记录。正式VNC、Pi原工程与既有会话未替换。

证据：`/home/ss/build/prism/validation/projective-2fb9bf89ba34899a-20261009T040150Z/REPORT.md`。
结果文档为构建后补记；代码、资源、测试和冻结产物未改动。后续7c2接新版本真实
Wayland任务开合与视觉核对，再单独评估材质保留层及投影阴影修复的性能。

## 7. 7c2独立实体屏预览（2026-10-09）

Pi已重新连接实体显示器，本轮改用DRM/libinput直接预览，不通过VNC观察动画。
使用上述同一已构建的代码/资源快照，在WSL暂存运行包；代码、资源、测试与冻结补丁
一致，只有构建后结果文档有补记。安装ELF先与完整构建记录核对，再仅在暂存副本剥离
调试信息。预览标为working-tree snapshot，不作为干净commit的发布包。

运行包位于Pi私有tmpfs；独立logind seat0/tty8会话由临时systemd服务管理，最长两小时。
未安装或启用新的持久服务，未替换已安装程序、原工程和既有远程会话。输出实际识别为
HDMI-A-1、1920×1080@60Hz；WM与Notepad首次呈现日志均报告V3D 4.2.14.0，实体Logitech
鼠标与Lenovo键盘通过libinput接入。60Hz是显示模式，不是动画帧率测量结果。

默认选用translucent（Tint）Dark，以核对180ms/140ms、底边16°的原始配方；Glass背景
取样仍即时降级，不以替换模糊材质来声称Glass动画已完成。用户需实际打开/取消Notepad
文件任务，观察翻起/收回、正文退后、边缘与结束后输入。用户随后确认先保留本版作为
后续开发基线；未提供逐项观察结果，不把首次呈现日志扩大为全部视觉或帧率验收。

启动前后76文件、18,808,535字节的全量SHA256/ARM64/直接运行库核对通过，供电状态
0x50000、当前位零。证据及退出指令：
`/home/ss/build/prism/validation/physical-2fb9bf89ba34899a-20261009T041557Z/REPORT.md`。
