# 包前端与 Host 统一入口

D7b2b 当前开发契约，不增加版本号。包清单使用 `frontend.master` 与可选
`frontend.preview` 描述两个独立闭包；删除顶层字符串 `ui`/`preview`。

## 1. 元数据与来源

每个入口包含 `application`（逻辑模块 ID）、`provider`、`root`（来源内目录，空串表示根）、
`entry`（相对 root，显式 document 必须带 #导出）、`kind`（view 或 loading）、`requires`、`sources`、
`modules`、`resources`。resources 为 `{authority,source}`，目录相对 application.root，
图片通过 `import resource "res://authority/file.png" as Art; U.Image(Art)` 使用。Preview 只能 view。sources 元素为 `{id,kind,path}`，kind 为 directory
或 pack，path 为包内相对位置，`.` 仅表示目录包根。modules 为 `{provider,manifest}`。
模块 ID/依赖不携带作者版本。注册只在当前入口内有效，Master-only 来源不进入 Preview。

下面是 manifest 的 `frontend` 字段示例；业务 DSO、assets、window 等包字段仍按
应用包规范提供。两个入口的注册分别构造，不共享隐含的来源目录。

```json
{
  "master": {
    "application": "App.notes",
    "provider": "app",
    "root": "",
    "entry": "master.prism#Main",
    "kind": "loading",
    "requires": ["Prism.Controls", "Prism.Core", "Prism.Loading"],
    "sources": [{"id": "app", "kind": "directory", "path": "."}],
    "modules": [],
    "resources": [{"authority": "App.notes", "source": "assets"}]
  },
  "preview": {
    "application": "App.notes",
    "provider": "app",
    "root": "",
    "entry": "preview.prism#Splash",
    "kind": "view",
    "requires": ["Prism.Controls"],
    "sources": [{"id": "app", "kind": "directory", "path": "."}],
    "modules": [],
    "resources": []
  }
}
```

额外模块用独立 source（directory/pack）和 `{provider,manifest}` 注册，`requires`
列出模块 ID；不在控件或 import 内填作者版本。来源最多 16 项，模块、依赖、资源
挂载各最多 64 项，重复身份或无效引用在清单边界拒绝。

清单读取只校验语法、边界和引用关系。来源 canonical/类型/越界检查在任务获准预算后
执行；不预读 Master 或 deferred 文件。目录包根是 launcher 已解析的可信根，包必须在
实例生命周期保持不可变；canonical 检查和现有 provider 防护不宣称恶意并发改名下的
文件系统沙箱。业务 DSO 与 assets 仍是包完整性要求，提前验证其存在不等于加载 DSO。

## 2. 调度与生命周期

Host 为 Preview 和 Master 各持有同一种加载协调器。准备与来源复核均在 worker，
仅发布结果可安装；Preview 首次像素提交启动 Master CPU 准备，实际呈现后才替换
Preview/创建业务。Master loading 按注册 Slot、依赖 DAG 及布局顺序组合；deferred
只在真实 Master 呈现后调度。取消、失败、迟到结果及输入租约沿用统一任务规则。

## 3. 预算与来源一致性

小单元配置：来源 4 MiB、结果 16 MiB、工作空间估计 64 MiB，每次准备约 84 MiB；
默认会话 256 MiB、64 MiB headroom 可以容纳两项及少量保留输出。该值是预算估计，
不是 RSS 硬上限或实际加速证明；真实 retained pressure 明确失败，不改变全局预算。
大图形或闭包超出配置时报告失败，不偷偷退回旧 parser。

发布后的 deferred View 另经工作线程 `MakeFrontendRegionTask` 校验：选中入口必须
匹配 Loading 声明，并与 Master 的 Loading/Layout/critical 发布快照保持相同来源
上下文、catalog/能力/编译实现及重叠模块/文件/资源包内容。模型初值同时校验。
校验成功的 View 保活输入及预算；依赖失败只诊断该延后区域，已安装 critical 保留。
协调器不在 owner 同步读文件，不在组合时重新打开资源 URI。

## 4. 安装与模型

安装继续使用 owner 事务与有界图片注册，不在 worker 访问 Scene/Wayland/GPU/业务。
主题、动效及共享系统面板作者入口另属 D7c，不将本轮 Host 迁移视为其完成。

枚举模型保留注册类型身份，例如动态图标声明 `network_icon: Core.Icon`，
不能使用普通 String 代替；Loading.Binding 的 wire 类型仍为 string，初值须符合
模型的枚举约束。组件命名和属性解析始终通过注册描述，不通过控件名称分支。

view 入口在安装时即需要完整模型：未有 Loading.Binding 提供初值时，为模型声明
显式默认值（如 `status: Core.String = "Preparing"`）。不把缺失 required 模型自动补零；
业务 create/Ready 始终晚于 Master 安装，不能作为安装初值来源。

分阶段 SceneConstruction、同步安装及共享反馈面板的独立场景都必须在构造时传入
模型初值，随后安装提交再使用最新 binding 做事务校验；不能先创建场景再补 required
模型。反馈提示的输入接纳与计时服从窗口恢复动画的输入屏障，Closed 端点接纳后
才开放恢复动作；已有输入不会被重放。

## 5. 计时与验收口径

FrontendTimings.read_us 记录任务内来源上下文创建，prepare_us 记录 PrepareFrontend
全过程（包含闭包 IO 和编译），两者不解释为纯磁盘与纯 CPU 时间。并行准入证明不等于
启动加速比，预算预约不等于实测峰值，V3D 原生通过不等于实体屏视觉或动画 FPS 验收。

D7b2b 的实现与原生记录见[实施计划第 24 节](DSL_MODULE_IMPLEMENTATION_PLAN.md#24-d7b2b包前端与-host-迁移)。
