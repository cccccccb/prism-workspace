# Owner 任务的二维几何呈现

> **封存提示（2026-10-14）：** 本文保留7b4客户端同根buffer任务二维组变换与历史
> 验证记录；对应任务专用Scene/Builder入口已撤出生产构建/安装。当前任务窗口由同一
> Host导出独立dialog，再由WM处理父窗口与dialog的整体运动，见
> [WM surface呈现](WM_SURFACE_PRESENTATION.md)。typed Motion配方、通用子树绘制、
> 局部opacity和投影数学仍可复用；下文旧客户端采用/输入与性能记录不作为新路径证据。

阶段：7b4。承接任务生命周期、独立退场绘制值和统一时钟；真实透视仍属于 7c。

后续7c新增投影字段与翻起，见[任务投影呈现](OWNER_TASK_PROJECTIVE_CONTRACT.md)；
本文件保留二维版本的实现与实际验证记录，不将其扩大为投影验收。

## 呈现边界

- 标准 provider 的任务槽由 SDK 组合，直接位于应用 Card 根下。槽之前的正文子节点
  作为一个整体运动；窗口根的背景、外框、阴影及裁剪保持稳定。槽之后的浮层不加入正文。
- 不修改 Blueprint、布局和 InputSnapshot 坐标，也不切割整窗 DrawCommand 数组。
  DisplayListBuilder 按解析树的明确槽边界生成组变换和组透明度，保留原始绘制顺序。
- 任务独立导出分成祖先上下文、子树命令、祖先收尾。变换插在祖先上下文之内、
  任务子树之外；祖先裁剪不会随面板平移。退出仅保留任务子树，正文每帧使用最新内容。
  关闭组合再次核对当前祖先裁剪/变换/透明度上下文；上下文改变则撤下旧片段并即时完成。
- 图片资源保活、backdrop 效果关联仍未扩展。现有不支持材质继续使用即时路径；
  几何正文中的 backdrop 也必须拒绝，不删除材质来强行动画。

## 当前主题配方

当前 MotionSet 不写作者 version，TaskPresentation 是显式可选能力块；声明时三个
角色都需齐全。二维效果可将 rotateX 设置为0；完整投影契约见任务投影规范。
Theme 输出 schema 5 保持现值，既有 wire 检查保留。运行期不解析 DSL，WM 只运输
已有主题数据，不解释客户端场景。

```prism
MotionSet("example") {
    Timing("enter", durationMs: 180, easing: "easeOutCubic")
    Timing("exit", durationMs: 140, easing: "easeInCubic")
    Transition("task.open", timing: "enter")
    Transition("task.close", timing: "exit")
    TaskPresentation {
        PanelHidden(translateX: 0, translateY: 14, scale: 0.98,
                    originX: 0.5, originY: 1, opacity: 0)
        OwnerOpen(translateX: 0, translateY: -4, scale: 0.98,
                  originX: 0.5, originY: 0.5, opacity: 0.92)
        PanelProjection(rotateX: 0, distance: 900)
    }
}
```

配方仅声明 SDK 提供的呈现角色，不包含应用 ID、控件名或业务动作。
所有姿态参数必填，拒绝未知/重复字段、非有限数和越界值。位移为逻辑像素，范围
[-512,512]；scale 范围 [0.5,1.5]；origin 和 opacity 为 [0,1]；PanelHidden.opacity
必须为 0。声明时必须恰有一个完整配方；不声明时只使用时序能力。

## 时间与输入

- 沿既有绝对单调时间轨迹取 reveal。面板由 PanelHidden 插值到恒等姿态；正文由恒等
  姿态插值到 OwnerOpen。关闭使用最后实际采用的 reveal 原路返回，不按帧累加。
- Opening 继续沿原 token 门禁锁住任务输入；Open 终值面板为恒等姿态，匹配采用后
  才可交互。正文在模态期间由既有屏障阻止操作。
- Closing 立即退休业务任务和旧模态输入；如果正文仍在几何恢复，使用独立呈现门禁
  暂停普通正文输入，直到 Closed 终值实际采用。生命周期清理事件仍正常处理。
  这个门禁不保留旧任务、不延迟结果，不伪装 enabled=false 或新的模态任务。
- 仅透明度的退场不移动正文，保持既有正文即时可交互行为。中断/UI 替换释放门禁；
  几何退化到即时终值时，在终值采用之前仍保持已建立的正文门禁。

## 实施与验证

本批接入 typed 配方、结构化绘制边界、二维组变换、正文恢复门禁。优先验证主题
编解码与必要 wire 检查、固定祖先 clip、正文更新、最后采用值续关、终值采用前门禁、
移动阴影的旧/新损伤覆盖。交叉构建和目标执行结果分别记录。

Pi 回归使用冻结产物；WSL 后续开发可与其并行。性能测量独立安排，不作为本批
所有功能的重复前置门槛。此批不宣称 GPU 保留层、全材质运动或真正透视翻起。

## 2026-10-09 实施记录

上述二维边界、MotionSet v2 / Theme schema 4、标准 provider 接入与正文恢复门禁已实现。
prism 配方为面板 14px / 0.98 scale，正文 -4px / 0.98 scale / 0.92 opacity；subtle
使用更小幅度，instant 继续零时长。原有时序仍由独立文件定义。

WSL GCC 14 ARM64 全量构建完成，222 个 ELF 记录哈希；使用清洁官方 Skia SDK。
冻结未提交源码快照 `c231a261a57114534e02125dd8f9b78f0f40e95600da5f2ab4ae9e017ff820ec`
在 Pi 私有 RAM 中同轮执行相关 **12/12**。SDK 门禁覆盖 18 组，透明度/几何 raster
组合覆盖 7 组；组数不表示 GPU 帧率。整轮前后核对 22 个部署文件，单项仅核对依赖。
Pi 运行冻结快照时，WSL 并行完成全量构建；测试和安装包保持独立。

证据：`/home/ss/build/prism/validation/geometry-c231a261a5711453-20261009T033435Z/REPORT.md`。
首次 11/12 的错误测试断言与失败快照保留；修正后结果来自完整的新轮。
全部供电记录为 0x50000，当前位为零；历史位按用户已有继续运行的要求显式保留并确认。

本次目标执行为 native unit / 受控 SDK metadata / CPU raster。新二维版本的真实
Wayland/V3D、用户视觉和性能数据仍待独立验收，不能沿用旧 7b2 版本的通过记录。
正式 VNC 未替换。验证结果文档在构建后补记，不改变已冻结的生产代码和测试产物。
