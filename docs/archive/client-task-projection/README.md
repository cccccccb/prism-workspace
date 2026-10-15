# 客户端任务窗口投影封存

日期：2026-10-14。用户决定首版窗口级投影由 WM 处理，并移除客户端任务窗口投影运行链。

## 保存内容

- `sources.tar.gz`：迁移前相关源码、测试、主题动效与设计正文，共 60 文件。
- `manifest.json`：基线 Git commit、每个归档文件的 SHA256/字节数及归档 SHA256。
- `supporting-sources.tar.gz` / `supporting-manifest.json`：移除最后专用接口前的七个
  Scene/DisplayListBuilder 与独立测试参考支持文件；与原 60 文件归档分开记录。
- 归档包含当时尚未提交的工作区内容；不能只用基线 commit 重建相同源码。
- 历史 Pi 证据继续位于原 WSL 验证目录，入口见归档内 `RETAINED_PAINT_DESIGN` 的引用
  及当前 [通用绘制内容复用记录](../../RETAINED_PAINT_DESIGN.md)。

这是源码参考快照，不是独立可构建包、已发布版本、当前测试结果或兼容路径。
归档不进入 CMake、Host 启动链或生产安装包，不应解压回生产目录并启用两套任务动效。

## 退出生产链的内容

`client_application_task_motion.cpp`、`client_application_task_motion_frame.cpp`、
`client_application_task_motion_p.hpp`、`client_application_task_paint.cpp` 已从当前源码移除。
FramePacket 不再携带任务运动样本或客户端关闭绘制候选，SDK 不再推进任务窗口的
逐帧投影/透明度时间轴，也不把 retained 任务命令拼接到主窗口来播放退出动效。

最后的任务专用生产接口也已撤下：`TaskMotionTimeline` / `TaskMotionFrameStamp`、
`TaskPaintSource` / `TaskPaintFragment` / `ComposeTaskPaint`、Scene 的 `CaptureTaskPaint` /
`CaptureTaskLayer` / `CaptureTaskOpacityFrame` / `CaptureOwnerTaskFrame`，以及
`DisplayListBuilder::BuildOwnerTaskFrame`。对应生产实现与 `prism_task_motion_core` 构建目标
已移除；四个旧专用测试源和目标退出工作树与 CMake，源码仍可从上述归档取回。

通用 `SubtreePaint`、`VisualPresentation`、`PushPaintPresentation` / `PopPaintPresentation`、
透视数学和 `BuildSubtree` / `CaptureSubtree` / `BuildWithSubtreeOpacity` 继续提供应用内部
绘制能力。Paint Scene 与 Paint Graph 的独立参考、绘制顺序、已捕获子树、CPU/GPU 各自
exact 像素回归保留，使用 tests-only 通用节点分组与子树组合辅助代码；通用透视绘制测试
保留，旧 TaskMotion recipe 断言退出。

业务 TaskSession、TaskPresentationSession、模态输入/终态采用校验、通用 PaintContent 与严格缓存继续有效。
共享投影数学和现有通用绘制测试不代表旧任务窗口运行链仍在执行；窗口级动效消费方
改为 WM。主题当前 typed 动效参数沿用，不增加产品、SDK 或协议版本。

当前方向与实现记录见 [WM surface 呈现](../../WM_SURFACE_PRESENTATION.md)。
任何新验证必须绑定新源码/构建，不复用封存测试的旧通过结论。
