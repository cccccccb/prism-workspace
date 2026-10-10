# 注册式布局与前端候选组合

日期：2026-10-10。D7b2a/b2b 当前开发契约，不增加版本号。

## 本批边界

类型化布局与组合任务现已接入生产 Host 的包前端加载链，
见 [DSL_PACKAGE_FRONTEND.md](DSL_PACKAGE_FRONTEND.md)。生产代码切换与正式桌面部署、
实体屏视觉验收分别记录，本文末保留 D7b2a 原批次的 CPU 验收证据。

`Slot` 是注册的编译期类型，使用 TypeKey、TypeLowering::Slot 和 PropertyKey 指定
挂载身份字段。字段只接受有界静态字符串，不存在 Scene/native 属性槽。支持 import
别名、组件模板、常量及参数代入，不通过识别作者控件名称或改写语法树实现。

## 布局候选

显式请求 FrontendKind::Layout 才允许 Slot；View 不接受 Slot。布局展开后生成不可变
PreparedLayout，持有 PreparedComponent 和稳定子节点路径。路径在模板展开、Content
投影、几何声明剥离后计算，不能使用原始 AST 子节点下标。

Slot 不可嵌套，不可位于 Visual 子树。占位内容必须无输入能力、动作或手势；保持
声明顺序。挂载 ID 唯一，最多 128 个。完整的 Slot/加载单元双向匹配在组合时校验，
单独准备布局不读取加载计划、组件文件或 deferred 内容。

## 组合任务

输入是已完成来源复核的 Loading、Layout 和 critical View 发布结果。各结果保留各自
预算租约。组合任务另行预留结果和临时工作空间，失败只返回诊断，不修改旧界面。
任务不解析 DSL、不创建 Provider、不读文件、不触碰 Scene/GPU/业务模块。

加载计划来自类型化 LoadDefinition，保留原有 critical/deferred/after 和 Binding。
挂载 ID 与导出文档名是不同身份：由声明的文件路径和可选 #Export 匹配候选，不要求
导出名等于 Slot ID。组合验证同一应用、catalog、编译实现、能力集及重叠来源/模块/
资源快照一致，防止混入不同准备批次的公共依赖。

相同 Provider ID 的可信注册位置/类别必须一致；文件资源包即使读取互不重叠的
条目，容器摘要也须相同。源码模块的 implementation 摘要包含当前入口闭包，
不同入口正常会不同；组合比较模块定义和重叠来源，不要求这些闭包摘要相等。
根目录位置身份来自可信注册参数，不能代替文件系统原子锁或后续包根安全解析。

组合保持布局绘制顺序，不受 worker 完成顺序影响。全部 critical 单元必须提供且只
提供一次；deferred 不可提前参与组合，仍保留惰性占位。Host 在 Master 实际呈现后
启动 deferred，经独立 FrontendRegionTask 验证入口、公共来源快照和模型约束后安装。
该验证持有 Master 与单元输入租约；加载协调器不在 owner 同步读文件或编译。

注册属性约束、model/主题契约、组件来源跟踪和图片引用随组合保留；Loading 初始
Binding 必须满足每个组件的声明与注册属性约束。模块闭包可能包含多个文件，单文件
上限由 SourceProvider/模块解析保证；组合对各闭包字节保守求和并保持 8 MiB 总上限，
不再把一个完整模块闭包误当成单个 1 MiB 文件。图片不计入 DSL 文本上限。

占位的无输入呈现动画可以保留；它们继续使用现有统一动画/属性槽。组合保留动画
声明，不驱动时钟、渲染线程或业务模块。

冻结快照的发布检查不等于文件系统原子事务；发布后组合使用已有不可变值，不重新
打开 URI。共同来源如在不同单元准备之间变化，组合拒绝。独立文件的外部后续修改
不会改变已经发布的候选。

## 后续

D7b2b 已同步迁移包元数据、应用资源和 Host Preview/Master，并完成隔离 Wayland/V3D
原生回归。D7c 收束主题/动效、共享系统面板和作者工具，继续补齐 Skill 示例并移除
相应旧入口。实体屏视觉与性能测量仍独立进行。

Host 的单元预算必须支持实际并行准入：当前默认准备请求约 104 MiB，默认会话
256 MiB 加 64 MiB 工作余量不能同时准入两份默认准备请求。Host 使用
SmallFrontendTaskLimits（4 MiB 来源、16 MiB 结果、64 MiB 工作空间，约 84 MiB），
已验证两项真实准备任务同时准入。不能据此承诺未测得的峰值占用或启动加速比。

## 作者与任务示例

以下格式已用于生产应用包；入口必须由包 frontend 元数据选择。

```prism
// Start.prism
import Prism.Loading as L;
export document Start {
    L.Interface(layout: "Layout.prism#Frame") {
        L.Binding(name: "title", type: "string", initial: "Notes")
        L.Component(id: "content", source: "Content.prism#Editor", phase: "critical")
        L.Component(id: "library", source: "Library.prism#List", phase: "deferred",
                    after: ["content"])
    }
}
```

```prism
// Layout.prism：挂载路径在组件模板展开后形成。
import Prism.Controls as U;
import Prism.Core as C;
component Mount(id: C.String) {
    U.Slot(component: $id, flex: 1) { U.Text("Loading") }
}
export document Frame(title: C.String) {
    U.VStack {
        U.Text($title)
        U.HStack { Mount("content") Mount("library") }
    }
}
```

```prism
// Content.prism：导出名 Editor 无需等于挂载 ID content。
import Prism.Controls as U;
import Prism.Core as C;
export document Editor(title: C.String) { U.Text($title) }
```

分别准备并发布 Loading、Layout、critical View，再提交以下具名工作对象生成的任务。
TaskCompletion 的消费仍在 owner 线程；出错时保留之前的 Scene。这里不预读 Library。

```cpp
FrontendCompositionRequest request;
request.id = task_id;
request.loading = published_loading;
request.layout = published_layout;
request.critical = {{"content", published_editor}};
request.package_root = trusted_package_root;
channel->Submit(MakeFrontendCompositionTask(std::move(request)));

// 取得成功的 FrontendCompositionOutput 后，持有它读取 Plan，
// 或将 View() 交给现有 owner 安装事务；View 副本继续持有输出及输入租约。
```

## 本批验收

WSL GCC14 ARM64 全量构建 247 个 ELF。最终专项 4/4 与全量构建并行，随后同一冻结
源码在 Pi 上通过相关原生 63/63。覆盖注册名称/字段别名、模板和 Content 投影后的挂载
路径、几何声明剥离、Slot 错误和无输入动画、critical 绘制顺序、deferred 无预读、模型
初值、来源路径/上下文/资源包变化、结果预算、排队取消和完整租约释放。

82 个部署文件、154,660,722 字节整轮前后校验一致；单项仅校验其声明依赖。最终整轮
电源采样 0x50000/current=0。失败尝试及中断的首轮全量构建保留，修复后重新构建并
验收。本批未切换生产 Host，不代表 Wayland/V3D、实体屏、动画 FPS 或性能验收。

报告：/home/ss/build/prism/validation/dsl-frontend-composition-387350d18bcfc4db-20261010T042302Z/REPORT.md。
