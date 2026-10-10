# 主题与动效的模块作者入口（D7c1）

2026-10-10：已实现，相关原生门禁 75/75；[验收与后续](DSL_MODULE_IMPLEMENTATION_PLAN.md#25-d7c1主题与动效作者入口)。

主题、动效和应用使用同一条 `PrepareFrontend` 管线：来源快照、模块解析、注册类型与
属性绑定、typed domain lowering、内容锁及来源复核。入口结果由 `FrontendKind` 指定，
不依赖控件名称分支，不在解析失败时退回裸 DSL 或旧 parser。保持当前开发契约及已有
外部协议值，不增加作者版本。

## 作者文件

包入口固定为 `theme.prism#Default` 或 `motion.prism#Default`，其他文件由显式 import
进入闭包。不扫描并解析整个包；未引用的文件不会影响编译。包内文件导入、导出常量、
注册枚举和属性校验遵循现有模块规则。

```prism
// Values.prism
import Prism.Core as Core;
export const Duration: Core.Number = 240;
```

```prism
// motion.prism
import Prism.Motion as Motion;
import "./Values.prism" as Values;
export document Default {
    Motion.MotionSet("example") {
        Motion.Timing("spatial", durationMs: Values.Duration,
                      easing: Motion.Easing.EaseInOutCubic)
        Motion.Transition("window.geometry", timing: "spatial")
    }
}
```

具体枚举名称以 SDK 注册目录为准；标量字面值也按照注册字段契约绑定。
主题入口同样显式 `import Prism.Theme as Theme`，以 `Theme.Theme(...)` 为根，导出
`Default`。材质与动效仍由独立包描述，窗口管理器只消费规范化契约。

## API 与边界

- `PrepareTheme/PrepareMotion` 的字符串入口接收完整模块文档。内存 Provider 只包含
  该文件；需要其他来源的作者使用 `PrepareFrontend(index, request)`，磁盘包使用
  `LoadTheme/LoadMotion`。字符串入口不会隐式访问当前目录或磁盘。
- 磁盘入口由 DirectorySourceProvider 锚定单个包目录，拒绝父目录逃逸和符号链接；
  所有导入通过同一个冻结 index。包目录 ID 必须与规范化结果匹配。
- 单个主题或动效包的实际 DSL 闭包上限保持 64 KiB，包含入口和导入文件。候选结果
  持有来源快照和内容锁；不持有 AST、typed IR、Scene、Wayland 或 GPU 对象。
- 主题选择动效包后，两份候选均在生成最终主题快照前复核来源。编译失败或来源变化
  不得发布部分结果；当前主题选择/应用事务仍由既有调用方管理。
- 构建目录和安装包保留包内文件路径，新增模块文件不需要 CMake 中逐个列名。
- 本批统一编译和来源边界，现有同步主题调用点尚未改成预算任务；不能据此声称主题
  切换已异步、启动更快或动画帧率改善。

## 后续顺序

1. D7c1（已完成）：主题/动效入口、内置资源和相关测试同步迁移。
2. D7c2（已完成）：[Host 共享系统面板](DSL_SHARED_PANELS.md)接入模块准备/发布，
   删除相应裸前端入口。
3. D7c3（已完成）：[作者工具和 Skill 示例](DSL_AUTHOR_TOOLS.md)收束，删除旧 AOT/parser 的
   剩余调用与安装项；验收进度见实施计划。
4. D8：实体屏及启动/关闭/环境变化验收，之后回到材质与动画主线。
