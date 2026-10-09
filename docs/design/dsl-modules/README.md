# DSL 模块设计示例

状态：**D2 文档语法夹具，不是当前可执行应用示例**。五份 `.prism` 已由
`dsl_document_test` 实际解析；D3 已实现文件/源模块索引与词法查询，模板展开和资源包读取仍待 D4–D7。
CMake 仅在测试配置复制它们到 build/tests/fixtures，Pi 独立测试包显式部署并核对字节；
它们不安装到生产包；JSON 清单形状已由 D3 的 ModuleManifest 支持，整包仍不可执行。

设计契约：[模块/资源](../../DSL_MODULE_SYSTEM_DESIGN.md)、
[类型注册](../../DSL_TYPE_REGISTRY_DESIGN.md)、[实施顺序](../../DSL_MODULE_IMPLEMENTATION_PLAN.md)。
遵循[首次 Release 前规则](../../RELEASE_POLICY.md)：只使用当前 SDK 的一个开发契约，
不添加版本号、版本选择器或旧属性适配。

## 文件关系

```text
master.prism                 导出 Master；使用模块、文件与资源导入
preview.prism                独立轻量 Preview 闭包
ui/Layout.prism              稳定 Slot 布局
ui/Toolbar.prism             有参数的复用组件
widgets/prism.module.json    当前第三方 UI 模块清单形状
widgets/ui/Section.prism     可复用 children 模板
```

`Prism.Core/Controls` 已有 D1 注册元数据，`Loading` 域模块仍待迁移；这里的源码 import
语法已可解析为 AST；D3 可显式登记文件/清单并查询导出，完整语义与资源 import 仍待后续。示例的 import 都依据构建时 SDK Catalog
提供的当前实现；同一模块名只能对应一个实现，不维护已发布 API 的兼容目录。
D6 接入后，`res://org.prism.notes.widgets` 由示例模块清单的资源 mount 绑定；不会凭 authority
在系统中遍历搜索。应用来源 mount `org.prism.notes` 需在新的包元数据里显式提供。

`Cover` 展示图片资源引用；示意路径 assets/cover.png 未附图片，因而这些文件不组成
可运行包。后续实际样例会由构建工具产生资源包、准确条目摘要及 prism.lock；不能把
本目录直接复制为已支持 starter。资源模块不是现有业务 `.so`。

## 关键语义

- export document 是通用入口声明，内部 Loading.Interface 仍是注册域类型；没有 version 参数。
- Loading.Unit 的 component 值是待实例化的组件调用，不在 parse 时执行。
- Layout 的 Slot 决定顺序；导入依赖不替代 Unit.after，也不迫使所有资源同步准备。
- Toolbar 的 $title/$saveAction 是参数；Master 的 $document_title 由声明的 model binding 提供。
- Section 的 Core.Nodes 只接收编译期 children，不允许业务当标量更新。
- 模块清单不新增版本字段；内容 lock 用来源、摘要和依赖关系固定本次开发快照。
- literal 与绑定最后都使用 canonical PropertySlot；资源在 UI 线程链接，主题/动画
  继续走现有不可变帧管线。
