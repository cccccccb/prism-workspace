# WM 渲染与 scanout 启动策略

## 范围

这是 WM/显示后端的启动配置，不是应用、SDK 控件、DSL、主题或动画时间线的属性。
在 wlroots scene 创建成功后、连接输出布局与启动 backend 之前应用一次；运行过程中
不切换策略、不重建 scene、不增加帧轮询。当前统一影响 scene 的所有输出。

## 当前接口

```cpp
prism::wm::WlrServerConfig config;
config.scanout = prism::wm::ScanoutPolicy::Compose;
prism::wm::WlrServer server(compositor, config);
```

| 参数 | 含义 |
| --- | --- |
| `auto` | 允许 wlroots 尝试普通直接 scanout 及其实现支持的 overlay；仍需通过资格检查，不能保证直出 |
| `compose` | 跳过上述尝试链，使用已选择的 renderer 合成；GLES/V3D 保持 GPU 加速 |

默认 `auto`；Pi 部署显式选择 `compose`，不按 GPU 名称、架构、窗口名称或 app_id
在内核里写特殊判断。两项均保持现有 visibility、damage、modifier、材质、硬件光标、
frame callback、不可变快照和动画按时间采样的机制。

```sh
prism-wm --scanout compose
prism-session --drm --scanout compose
# 直接调用 supervisor 时同样只转发给 WM：
prism-session-runtime --scanout compose
# 后续诊断/其他设备可显式恢复尝试：
prism-session --drm --scanout auto
```

参数为两个独立 argv token；不接受未知值、缺值或重复 `--scanout`。已有
`--control-fd`/`--parent-pid` 的正整数校验保持。session/runtime 验证后只传给 WM，
launcher、业务模块和客户端不接收 scanout 参数。显示器或 Pi profile 的自动检测不在
本次接口内；选择由部署参数明确给出。

`WlrServerConfig` 是权威配置。初始化直接设置当前 scene 的 `direct_scanout`，不修改
进程环境；继承的 `WLR_SCENE_DISABLE_DIRECT_SCANOUT` 不覆盖 Prism 配置。该变量由
wlroots 创建阶段读取，最终生效值以 Prism 启动日志和 typed status 为准。操作员应使用
Prism 参数选择策略，避免混用底层诊断变量。`WLR_SCENE_DISABLE_VISIBILITY` 等其他
wlroots 配置未被本接口重写。

## 观测与边界

启动日志记录 policy 与 ordinary/overlay attempts。现有 `prism-msg status` 的 typed
`StatusReply.rendering` 增加：

```json
{
  "scanout_policy": "compose",
  "direct_scanout_enabled": false
}
```

这个布尔值表示当前 scene **允许尝试**，不是某帧实际成功直出、零拷贝、GPU busy
或实际 FPS。状态读写使用 typed DTO；首次发布前不增加 schema/SDK/产品版本。

D8b9 用相同生产和观察器 ELF、实际 1080p60/V3D 的默认→关闭→恢复确认该 Pi 负载
30→60→30FPS，见 [D8 第 15 节](DSL_D8_VALIDATION.md)。当前配置把已验证的策略边界
落在 WM 生命周期，不修改第三方 wlroots，不引入候选缓存或特定驱动的函数替换。
真实应用、任务投影、popup/材质、静置及尺寸/主题操作的结果另记于 D8，不能由此
接口设计或交叉编译推断验收通过。

D8b10 已完成同源码原生复测：unit 3/3、实体用例 8/8、两策略真实会话通过；
通用 continuous 的 compose/auto 约 60/30FPS，复杂 Notepad Square 翻起仍约 30FPS。
Pi 使用本接口的基线为 `prism-session --drm --scanout compose`；本轮仅私有验证，
没有替换正式服务。详细成本、残留问题与证据见 [D8 第 16 节](DSL_D8_VALIDATION.md)。

## 后续扩展

需要按输出、候选或能力动态选择时，先定义策略接口、身份、失败缓存预算和失效边界，
再拆解资格检查/纹理导入/output test；不能把当前 `compose` 基线扩展成未经验证的
驱动黑名单或宣称完整单函数/内核 fence 根因。真正的 fullscreen/overlay 效益独立测量。
