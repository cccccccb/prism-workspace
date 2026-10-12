# D8 集成验收与成本记录

## 1. 范围与顺序

本页接续[DSL 实施计划](DSL_MODULE_IMPLEMENTATION_PLAN.md)的 D1–D7，不更改当前视觉配方、
模块/SDK/包版本或历史兼容策略。源码及交叉构建在 WSL，Pi 只运行冻结的原生副本。

1. **D8a（已完成本节所列检查）**：实体屏、真实应用交互、材质/配色与尺寸恢复，
   以及已有 Host/launcher 启动探针的一轮基线。
2. **D8b（进行中）**：D8b1–b5 已收尾等待、Preview 通道、摘要复用、驱动准备及
   Master 提前派发；D8b6–b7 完成完整启动与 shader 缓存成本对照，用户确认保留实验、
   暂缓缓存生产接入。下一项测实际交互与连续动画逐帧成本，先归因、再确认方案。
3. 收束 D8 后回到[任务投影呈现](OWNER_TASK_PROJECTIVE_CONTRACT.md)的材质来源与保留层，
   再开放 Glass 的运动。稳定内容的 GPU 保留、渲染线程采样及投影阴影损伤各自验收。

## 2. D8a 冻结来源（2026-10-10）

- 提交：`e6835164566b71820e986277cdf5f197f458b18f`，D7c1–D7c3 一并提交。
- 完整源码指纹：`24fb398ce70f29729afa1a8f3a69ccd6dcf9cc896e404763ec7da7351c9fd21e`。
- WSL GCC14 ARM64 完整构建成功，记录 250 个 ELF；不在 WSL 执行目标 ELF。
- 已安装 ELF 暂存副本先与完整构建记录核对，再剥离调试信息；测试/probe 另包放置。
- 独立 logind seat0/tty8，临时 systemd 服务最长两小时；生产包及已安装远程会话未替换。
- Pi 私有 tmpfs 保存运行包、HOME、缓存、临时文件和日志；证据回读到 WSL。

本轮初次预览 runner 误用了 `prism_demo_player`，被 launcher 以未注册应用拒绝，
该会话已回收。随后按 manifest 的 `demo_player/demo_settings/prism_notepad` 修正 runner，
使用新的独立副本启动成功；失败记录保留，不计入通过结果。生产代码未为此修改。

## 3. 实体屏与环境检查

- 实际输出 **HDMI-A-2、1920×1080@60Hz**，WM 与客户端首次呈现均报告
  **Broadcom V3D 4.2.14.0**。60Hz 是模式参数，不是动画 FPS。
- 顶部栏、Dock、Music、Preferences、Notepad 通过统一 launcher/Host 启动。
  Logitech G502 鼠标和 Lenovo USB 键盘接入 libinput。
- 用户确认实体屏画面与操作正常：Music 播放、Preferences 主题切换、Notepad
  打开文件面板、取消与继续输入。该确认不扩大为每个动画配方或逐帧像素验收。
- Glass/Tint/Clear/Square × Light/Dark 共 **8 种组合**：launcher 应用成功，
  现有客户端主题安装确认与 WM generation/配色一致，三个应用的 instance/PID 不变。
- 不存在的主题明确拒绝，保留原主题及实例；不修改生产资源制造故障。
- **1080p→720p→1080p**：实际 DRM 模式变化、BSP 布局、客户端 committed/tile
  几何收敛且在输出范围内，实例不重启。最终恢复 **Glass Dark、1080p**。
- 启动及环境轮前后 **77 文件、25,618,664 字节**校验一致；单项只校验该项依赖。
  供电采样均为 `0x50000/current_flags=0`，既有用户供电例外未改写全局门禁。

实体屏独立副本仍用于人工观察。它不是 deb 安装或永久启动链切换；退出与 VT 恢复命令
存放于本轮外部报告。此前 D7 的 82/82 记录继续作为相应条件的证据，不冒充本轮重跑。

## 4. 启动基线

使用仓库已有 `demo_startup_probe` 和 `demo_launcher_startup_probe`，功能检查与耗时采样
分开执行。**8 组直接 Host + 8 组生产 launcher 配置全部通过**，各一轮：

- Host：1/2 个任务 worker、PrepareFrontend 冷/预准备、1/2 个真实 Music owner；
  检查 Preview 实际呈现、Master/deferred 安装、业务 Ready、主题响应、取消、关闭与预算释放。
- launcher：1/2 个活动预算、无/有待命池、1/2 个 Music 进程；观察真实启动事件，
  FirstPresented 必须为 V3D，并检查取消/退出和进程回收。
- 前后 **79 文件、39,064,989 字节**校验一致，单项仅校验所需依赖。

代表性单应用观察值如下；这是当前条件下单次观测，不能据此比较冷/预热优劣：

| 路径 | 配置 | 请求→Master 呈现 | 请求→内容完成后验证帧 |
| --- | --- | ---: | ---: |
| 直接 Host | 1 worker，未准备 | 1066.79 ms | 1277.72 ms |
| 直接 Host | 1 worker，预准备 | 823.07 ms | 1046.63 ms |
| 直接 Host | 2 workers，未准备 | 698.83 ms | 878.43 ms |
| 直接 Host | 2 workers，预准备 | 645.39 ms | 858.72 ms |

上述验证帧是所有 region/data 安装后额外改变主题的当前可见页帧；隐藏 Library 未绘制，
不是首次全内容呈现时间。launcher 的单应用 Preview+Ready 事件全部到达为
634.08–732.60 ms，事件时间为观察端收到 IPC 的时刻，不等同于 Master 呈现。

### 限制

- OS 页缓存未清除；Host 预准备与 launcher 待命池是两种不同的条件，不能混为缓存命中。
- 已安装远程桌面与独立实体屏桌面继续运行；隔离 headless V3D 探针仍与它们共享硬件。
  这不是独占 GPU/CPU 性能对照，也不据此设置默认并发参数。
- `frontend_prepare_us` 是已有 Host 前端准备指标；不是 DSL parse/compile/cache 的分项。
  旧 `Pump` processing 错误扣除了异步观察到的渲染线程 Wayland 等待，未准确统计 UI 自身
  poll，不能用于成本归因；D8b1 修正后才使用新口径。旧原始数据保留。
- 只采一轮，不把样本分位数、显示模式或首次呈现日志当稳定启动 SLA、动画 FPS 或输入延迟。
- 会话日志出现一次 libinput **29ms** 事件处理滞后；尚不能归因于 DSL、GPU 或供电。
  后续用帧链与负载对照定位，不用本轮用户操作正常的确认抹去该记录。

## 5. D8b 后续记录要求

以当前实现为基线，测试代码继续留在 `tests/`，不加入生产启动日志或生产包：

- 分别记录来源读取/快照、模块图/解析、注册式绑定、组件展开/准备、来源复核/发布。
  计时定义明确是墙钟还是 CPU；排队、执行与提交/呈现分开。
- 对真正存在的缓存记录身份、命中/未命中和失效原因；无跨请求缓存的阶段明确记为无缓存，
  不用待命进程、OS 页缓存或重复运行代替缓存命中证明。
- 分开统计来源、候选/index、已发布结果和安装者持有字节；记录预算结束、取消、失败、
  关闭后的释放。PSS 与 GPU 资源成本另列，估算 RetainedBytes 不是实际 RSS 上限。
- 目录换代/候选失败已有专项证据；尺寸变化本轮实屏通过。继续核对 scale、加载期间
  环境切换、快速关闭和材质降级条件，引用匹配的已有门禁并补齐具体缺口。
- Tint 投影配方的视觉质量、Glass 背景取样限制与材质保留层分别记录；当前 Glass
  的即时降级不能被主题切换成功或文件面板操作正常替代为 Glass 动画通过。

## 6. 证据

- 实体屏与环境：`/home/ss/build/prism/validation/physical-24fb398ce70f2972-20261010T111445Z/REPORT.md`。
- 启动成本：`/home/ss/build/prism/validation/startup-24fb398ce70f2972-20261010T112016Z/REPORT.md`。
- 风格检查通过：588 个生产文件、240 个测试文件，最长生产文件 687 行。
- 文档在构建和测试结束后补记，另存非 Markdown 输入一致证明；后续新部署须重建绑定完整指纹。

## 7. D8b1：owner 计时与上传事件等待（2026-10-12）

本批先落地源码已确认的问题；编译缓存、来源校验边界及共享面板依赖尚未修改。
后续按 **耗时检测 → 成本来源分析 → 用户确认 → 实施 → 针对性复测** 循环推进。
不同线程的并行区间不相加成启动总耗时；新测量条件不与 D8a 单轮混合推导优化比例。

### 计时契约

- `ClientApplication::WaitDurationNs()` 保留为异步观察到的 render owner Wayland 等待。
- `GetOwnerWaitStats()` 返回 UI owner 自身 poll 的累计墙钟纳秒、调用次数和零超时次数。
  Host 尚未打开窗口时的 poll 单独计数；一次 Host Pump 只汇总本次所在 owner 的两条路径。
- `HostStartupStats.pump_wall_*_ns` 为一次 Pump 的墙钟区间；`pump_wait_*_ns` 为该区间
  内自身 poll 的墙钟时间，含 syscall 开销及 poll 内调度延迟。
- `pump_processing_*_us` 为 wall 减自身 poll 的微秒值，仍含 poll 外调度延迟，不能叫 CPU。
- `pump_cpu_*_ns` 使用 `CLOCK_THREAD_CPUTIME_ID`，不包含 worker/render 线程；只有
  `pump_cpu_sample_count == pump_processing_count` 时，累计 CPU 样本才完整。
- `pump_poll_count/pump_zero_timeout_polls` 统计上述等待点；调用方控制 FD 的零超时
  readiness 检查不属于等待点。所有计数均不输出逐帧日志。
- 测试 startup probe 用 typed DTO 保存逐次 wall/wait/CPU/poll 样本，startup 前缀与
  后续验证帧分开。提交/呈现 milestone 仍为 owner 观察值，不改称 GPU 原始时间。

### 等待契约

图片请求和注册、场景构造仍受每轮预算约束。图片全部注册后，尚未收到当前资源 generation
的上传回执时不启动新的 UI 工作预算，通过 render/resource/control/terminal FD 等待唤醒。
上传回执表示后端接收并提交该纹理上传，不是 GPU 完成 fence。已有节点/注册预算耗尽时
仍允许下一轮继续；不增加固定 sleep。过期回执、取消与旧场景保留继续遵守现有身份规则。
进入等待前如果已消费 render 事件，当前 Pump 返回 Host 观察完成状态；不能先排空
上传/提交/呈现事件再无限等待下一条。每个实际事件批次只交回一次，不产生空队列轮询。

### 验证与成本结果

- WSL GCC14 ARM64 全量构建完成，251 个 ELF；Pi 冻结副本指纹
  `63a3567bc9b03ca10f3a01706ba5f4aadcfbcf6853248938560db694a6c249b3`，基于
  `e683516` 的未提交工作区，保存补丁与新增文件，不冒充干净提交部署。
- **12/12 专项通过**：10 个 CPU/SDK 用例，以及隔离 Wayland/V3D Host 19 场景和真实
  Notepad 4 场景。覆盖 owner 计时、控制 FD、已到达/等待中到达的上传回执、过期回执、
  取消保留原界面、资源、场景事务、关闭与运动呈现策略；不代表新实体屏或 FPS 验收。
- 功能结束后另采三轮 **24 组、36 个计时应用样本**。各组 native JSON 的成功、回收与
  预算释放检查通过。原 Python 汇总因重复嵌入逐 Pump 数据超过 8 MiB 文件限额而失败，
  原截断文件、错误日志保留，整轮原始结果维持失败；不得记为一次完整成功执行。
- 所有单组文件已回读并校验，在 WSL 重建汇总。修正测试探针的汇总写入方式，保留
  单组文件引用及完整统计，不再重复保存原始样本；使用全部 24 组离线验证等价性，
  汇总为 **97,073 字节**，未为写入修正重复跑三轮 Pi 采样。
- 汇总写入修正后 WSL 全量构建完成，指纹
  `008fa03b7e802132ded960ad76f76202b39466a6a314d281081a9706b594bd6d`；251 个 ELF
  与 Pi 已测构建逐项相同。该 Python 写入路径通过 WSL 原始记录重放，未称为新 Pi 原生测试。
- 183 文件/136,389,623 字节在整轮前后全量校验一致；单项只检查声明依赖。
  汇总异常后显式补做整轮末尾校验；诊断之后也完成全量校验。供电采样均为 `0x0`。
- 后续补充 FD 展开诊断前 Pi 重启，私有 tmpfs 副本消失；已保存的 native 数据、两份
  有界 syscall 诊断、源码/构建记录及哈希仍在 WSL。未修改正式服务或原项目/缓存/备份。

单应用三次观察的中位数如下。CPU/poll 对应启动前缀，包含 deferred/data 准备；与
请求→Master 的观察区间不同，不能相加。已安装桌面共享硬件、页缓存保留，样本少，
不与 D8a 不同环境计算提速比例或稳定 p95，也不解释为编译/GPU 的纯执行耗时。

| 配置 | 请求→Master 呈现 | 启动前缀 owner CPU | owner poll 次数 | 其中零超时 |
| --- | ---: | ---: | ---: | ---: |
| 1 worker，未准备 | 794.62 ms | 129.06 ms | 2177 | 46 |
| 1 worker，预准备 | 737.44 ms | 121.84 ms | 2009 | 45 |
| 2 workers，未准备 | 605.12 ms | 116.32 ms | 1193 | 49 |
| 2 workers，预准备 | 586.90 ms | 115.60 ms | 1161 | 51 |

### 当时的下一轮方案（后经用户确认，D8b2 已实施）

新数据表明上千轮 Pump 大多没有请求零超时。源码确认另有已完成通道保持可读的路径：
`TakePreviewCompletion()` 在 Preview 提交后停止消费，Host 却仍将其 channel FD 加入
poll；`TaskScheduler::SignalCapacity()` 会继续向该 capacity watcher 发通知。
Master 的每次结果回收可以重新使它可读，之后无人清空，造成无有效进展的立即唤醒。
有界 syscall 记录作为调度旁证；第一次未选中 ARM64 的 ppoll，第二次数组被截断，
均未据此宣称实际 ready FD 已被展开验证；第三次因 Pi 重启未执行。

建议 D8b2 优先在取到 Preview 准备结果后停止并释放该编译会话、移出等待集合，
由已发布结果保持准备数据生命期。保留其他仍需重试的 channel 容量通知。
以有界 Master 挂起/完成、控制唤醒、Preview 失败/取消与 Master-only 检查证明无漏唤醒，
再采相同配置确认循环次数和 owner CPU 的变化。不改变默认 worker/预算，不先开启
跨请求缓存。该方案未在本批实现；之后继续 Catalog 摘要复用与编译阶段分项。

证据：`/home/ss/build/prism/validation/owner-cost-63a3567bc9b03ca1-20261012T020429Z/REPORT.md`。

## 8. D8b2：Preview 通道收尾与成本定位（2026-10-12）

用户确认先收尾已完成通道，再定位更多可实施成本。本批仅修改 Preview 生命周期；
以下 Catalog/模板复用为下一轮方案，等待确认，不提前改变缓存、来源复核或 GPU 启动策略。

### 8.1 生命周期契约

`TakePreviewCompletion()` 取走一次终态结果后，停止并释放 Preview 编译会话。
有效结果移动到 `preview_completion`，由发布结果自己的 retention 保持准备数据及资源字节；
安装仍按原来的分步预算进行，安装完成才清理结果。失败、取消、过期身份和已失败 Host 的
终态结果也收尾通道；无效身份不能安装。未取得结果的会话仍按既有取消/关闭路径处理。

Host 的等待集合随 loader 释放而移除其 FD。Master、deferred 和尚需准入重试的 channel
继续接收容量通知；不关闭整个 scheduler，不增加固定延时或超时轮询。

新增 `host_preview_lifecycle_test` 使用实际异步编译，独立覆盖 6 个场景：

- 发布后删除来源文件，释放编译通道；准备结果和随后 staged install 仍保活图像字节与预算租约。
- 安装取消可释放结果，Host 关闭后预算归零。
- 挂起另一个 Master 工作时，Preview 收尾不取消它；排空已有容量通知后，poll 由借入的
  控制 timer 唤醒，调用方仍能读取 timer；释放 Master 后收到其实际完成结果。
- 失败、取消、过期 generation 和已失败 Host 的结果均移除 Preview 通道，保持原有身份规则。

这个 CPU/metadata 测试不声称真实 GPU 上传通过；相关原生门禁单独执行。

### 8.2 原生验证与启动复测

- WSL GCC14 ARM64 完整构建 **253 个 ELF**，源冻结指纹
  `fbcc077b6c302d09da115b01dc575bb25f93f70949136b3f9e080a09604fbeeb`，基于
  `e683516` 未提交工作区；保留源码补丁、新文件、构建记录、工具与 payload 清单。
- Pi **14/14 功能门禁**：12 个 CPU/SDK 项、真实 Wayland/V3D Host **19 场景**、
  Notepad **4 场景**。覆盖新生命周期、Master-only、控制优先级、失败/取消、延迟加载、
  资源、旧界面保留与预算回收；原生 compositor 均已回收。
- 功能检查后独立完成三轮 **24 组/36 个计时应用样本**，本轮 target 汇总实际写入成功
  （124,113 字节）；另一个 CPU 成本 probe 执行 45 个单元与 9 对 Catalog 测量。
  runner 共 16 项成功；两个成本 probe 不混算为功能门禁。
- **186 文件/155,175,686 字节**整轮前后全量校验一致，单项仅核对声明依赖。
  采样供电均 `0x0`；启动矩阵前后温度约 42.8/43.3°C、ondemand、采样频率 1.8GHz。
  这不证明整个区间恒定频率。正式桌面继续共享硬件，OS 页缓存未清除。
- 初轮生命周期夹具缺少 app_id，安装被既有 SDK 校验拒绝；补齐测试 metadata 后重建
  并重跑成功。初轮失败与其前后校验保留，不计为成功轮。
- 正式服务、Pi 原项目/缓存和 Windows 备份未改动；本批无新实体屏视觉或动画 FPS 验收。

单应用三次观察的中位数。前后轮并非同轮随机 A/B；表中为两轮记录的描述性对照，
不推导稳定提速百分比。owner CPU/poll 是含 deferred/data 的启动前缀，与请求→Master
不是同一区间，不相加。零超时仍用于实际待处理的分步工作和事件交回 Host。

| 配置 | owner poll，前轮→本轮 | owner CPU，前轮→本轮 | 本轮零超时 | 本轮请求→Master |
| --- | ---: | ---: | ---: | ---: |
| 1 worker，未准备 | 2177 → 87 | 129.06 → 63.10 ms | 32 | 694.37 ms |
| 1 worker，预准备 | 2009 → 86 | 121.84 → 63.27 ms | 33 | 684.39 ms |
| 2 workers，未准备 | 1193 → 93 | 116.32 → 86.78 ms | 39 | 548.89 ms |
| 2 workers，预准备 | 1161 → 93 | 115.60 → 82.79 ms | 40 | 531.68 ms |

### 8.3 分项来源与下一轮方案

新增 `tests/probes/frontend_cost_probe.cpp`，只进入测试构建，**不安装、不进入 deb**。
使用生产 `PackageFrontendRequest`/`MakeFrontendTask`/`MakeFrontendPublicationTask`，
实际准入到单 worker，逐单元记录任务函数墙钟与线程 CPU、已有 index setup/prepare 指标及
发布函数 CPU。所有输出释放后检查预算归零。Catalog 摘要与空索引另测 9 对。

该探针是串行 CPU 分项诊断，不模拟 Master 的并行图，也不含 composition、Scene 安装、
业务、Wayland 或 GPU。任务函数 CPU 不含调度/预算等待；index setup 和 prepare 是嵌套的
墙钟子区间，不能与任务 CPU 相加，prepare 仍包含闭包 I/O/hash，不称为纯 parser CPU。

| 来源 | 本轮测量与代码依据 | 决策 |
| --- | --- | --- |
| 冻结 SDK Catalog 重复摘要 | 摘要 CPU 中位 **18.64ms**，空索引 CPU **18.64ms**；`ModuleIndexBuilder` 每次调用 `CatalogContentDigest`，后者重建 JSON 并 SHA；每轮 Music 流程 15 个单元重复建立索引 | **下一轮优先**：冻结 Catalog 实例内惰性复用摘要 |
| 重复编译相同组件入口 | Master 11 units 只有 7 个不同入口；transport 3 次、header 2 次、compact_library 2 次。transport 每次 prepare 墙钟中位约 **5.94–6.00ms**，header 两次各约 **9.11ms** | 摘要复用后复测，再考虑每个 Master 内有预算上限的不可变模板复用与 single-flight |
| 目录/index 准备与编译 | 三轮各 15 单元，任务 CPU 总和 **443.98–478.89ms**；其中 index setup 墙钟总和 **340.26–367.21ms**、prepare **103.58–112.86ms**。index setup 包含上述摘要成本 | 不把嵌套指标重复相加；摘要修复后再拆剩余成本 |
| 发布前来源复核 | 三轮各 15 个 publication 任务合计 **3.99–4.95ms CPU**；候选编译内部的另两次复核仍在 prepare 区间中 | 当前保留发布校验；不能用这个小值代表全部来源 I/O，更不能据此直接跳过安全复核 |
| EGL 初始化与首帧绘制 | 单应用中位 EGL **97.53–99.17ms**、首帧 Render **92.01–92.42ms**；计时点分别在 `EnsureRenderer` 和首次 `Render` 调用外围 | 独立候选；需再拆驱动/CPU/提交等待，当前墙钟不能称为纯 GPU 时间或保证可消除成本 |

15 单元包括 Preview、Master entry、layout、11 components（含 deferred）、shared Feedback。
重复入口的 prepare 包含闭包分析/绑定/展开/准备与复核；不存在已实现的跨请求编译缓存。
重复组件整体任务 CPU 与重复 Catalog 成本重叠，不能把两项收益相加。

**当时提出的 D8b3 实施边界（用户随后确认，实施与复测见第 9 节）：**

1. 为不可变 `FrozenCatalog` 实例关联线程安全的惰性摘要状态，成功后同一实例只计算一次；
   异常不得留下有效摘要，保持原异常行为。标准与自定义 Catalog 都经过同一接口。
2. 保持现有 canonical JSON/SHA 字节、内容锁与自定义注册敏感性；不同冻结实例不因地址
   复用而串缓存。不以单个 SDK 全局常量替代真实 Catalog 身份。
3. 摘要算法仍在 module 层，避免 schema 反向依赖 compiler/module；不新增版本、全局
   无界映射、来源缓存或历史兼容层。
4. 先验证重排等价/变更失效、扩展/主题/动效/geometry、双 worker 同实例并发、异常与
   租约释放，再按同一探针复测。首次计算成本继续保留，不承诺消除所有启动成本。

本轮方案只落地这一项；再依据新数据决定模板/重复闭包缓存的范围、身份、取消及预算方案。

证据：`/home/ss/build/prism/validation/owner-cost-fbcc077b6c302d09-20261012T023325Z/REPORT.md`。

## 9. D8b3：冻结 Catalog 摘要复用与复测（2026-10-12）

用户确认先实施 Catalog 摘要复用，再依据实际数据决定组件缓存。本批实现摘要复用，
组件缓存暂缓；下一轮优先分析 EGL 初始化与首次 Render 的剩余成本来源。

### 9.1 实现契约

`FrozenCatalog` 内持有固定 32 字节摘要和 `std::once_flag`，通过 `CatalogLease` 共享、
不可按值复制。`CatalogContentDigest()` 在 module 层首次请求时按原来的
`CatalogSnapshot → canonical JSON → SHA` 路径计算完整临时结果，成功后才发布字节。
并发请求同一实例等待这次初始化；之后直接复用。异常不发布成功状态，可继续重试，
保持原来的 `ModuleError` 类型、code 和 message。

不同 Freeze 实例拥有各自的状态，Builder 后续变更不会污染旧快照；没有地址索引的
全局映射、版本变更或 schema 对 module/crypto 的反向依赖。生产代码不增加测量日志。
来源闭包、内容锁、发布前复核、任务预算与安装路径继续使用当前契约。
复用只覆盖同一进程内共享 Catalog 的任务；当前 launcher 使用独立进程，不能把它
解释成进程间共享缓存或 Zygote 的共享内存收益。

新增 `catalog_digest_cache_test`，只进入 tests：8 个线程同时首次直接/经索引读取同一个
自定义目录，检查重复读取、重排等价、默认值变化、新旧冻结快照隔离和标准目录读取；
并发与连续失败均保持原异常，不返回未初始化摘要。固定的空 Catalog canonical JSON
独立锚定摘要字节。现有扩展/值/geometry/主题/动效、模块锁与编译测试覆盖相关注册契约。
旧成本报告未保存标准目录摘要文本，因此不宣称做了跨二进制标准摘要逐字节比较。

成本探针补记首次摘要 CPU/墙钟及摘要文本，保留原来的 9 对重复测量和 45 个单元，
仍不安装、不进入 deb；首次调用成本和复用成本分开记录。

### 9.2 同配置基线与原生验证

- WSL GCC14 ARM64 全量构建 **254 个 ELF**，冻结指纹
  `0b11d2874989d20016bee9c8023f3ebf85825c8e76ae6a94b612cd63d1ccba22`，
  基于 `e683516` 的显式未提交工作区。clang-format 19/规范检查通过，589 个生产文件、
  244 个测试文件，最大生产文件 687 行。
- WSL 构建期间，在保留的 D8b2 冻结副本上重新取得同配置基线：三轮 **24 组/36 应用**
  和 CPU 探针 **45 单元/9 对 Catalog**；前后 186 文件/155,175,686 字节一致。
  这次比较使用新取的 `catalog-baseline-cost.json` / `native-catalog-baseline`，
  不以第 8 节原来的采样替代。
- 新冻结副本 Pi **32/32 功能门禁**通过：30 个 CPU/SDK 项、真实 Wayland/V3D Host
  **19 场景**和 Notepad **4 场景**。包括摘要并发/失败、注册与内容锁、编译/组合、
  Preview 生命周期、资源、取消、关闭与预算回收。不是历史迁移全套的 32 项计数。
- 功能检查后独立执行三轮 **24 组/36 应用**与 CPU 探针 **45 单元/9 对 Catalog**；
  两个成本探针不混入功能门禁，总 runner 项数 **34/34**。真实 compositor 均回收。
- 新副本 **204 文件/190,931,262 字节**前后全量校验一致，单项仅核对声明依赖；
  定时采样没有并发后台哈希。两轮所有供电采样均 `0x0`，ondemand、端点频率 1.8GHz。
  基线温度约 37.0→40.9°C，新轮约 40.9→42.8°C；不证明区间恒频或独占硬件。
- 证据已回读 WSL 并校验归档。正式桌面、Pi 原项目/构建缓存及备份未修改。
  本批不包含新实体屏视觉或动画 FPS 验收。

### 9.3 摘要复用收益

下表是相邻顺序采样的描述性对照，正式桌面共享硬件、OS 页缓存保留，没有随机 A/B
或稳定分位数保证。重复摘要/空索引各取 9 次中位；单元合计是每轮 15 单元的范围。
探针 CPU 为线程时间，微秒级复用指标包含测量开销。

| 指标 | 复测基线 | 摘要复用后 |
| --- | ---: | ---: |
| 重复 Catalog 摘要 CPU 中位 | 18.598 ms | 0.945 µs |
| 空索引 CPU 中位 | 18.598 ms | 9.963 µs |
| 首次摘要 CPU | 旧探针未计时 | 25.253 ms（单次观察） |
| 每轮 15 单元编译任务 CPU 合计 | 444.40–447.38 ms | 88.05–90.39 ms |
| index setup 墙钟合计 | 341.92–345.10 ms | 1.80–1.96 ms |
| prepare 墙钟合计 | 102.12–102.56 ms | 86.17–88.36 ms |
| publication 任务 CPU 合计 | 3.72–3.76 ms | 3.73–3.80 ms |

首次摘要仍需真实计算；探针先完成这次计算再执行后续 15 单元，不能用该单元总和声称
每个新 Host 都免除了首次成本。index/prepare 是嵌套墙钟，不与任务 CPU 相加；
prepare 仍含来源读取、闭包/hash、绑定、展开与来源复核，不称为纯 parser 成本。

单应用配置，每项三次的中位数：

| 配置 | 请求→Master，基线→本轮 | 请求→全部内容验证，基线→本轮 |
| --- | ---: | ---: |
| 1 worker，未准备 | 683.75 → 402.64 ms | 842.12 → 511.30 ms |
| 1 worker，预准备 | 667.62 → 385.92 ms | 831.69 → 489.60 ms |
| 2 workers，未准备 | 545.62 → 361.87 ms | 688.26 → 460.88 ms |
| 2 workers，预准备 | 521.92 → 349.99 ms | 664.53 → 448.80 ms |

这里“未准备/预准备”沿用原矩阵的 Host frontend prewarm 开关，不表示清除 OS 页缓存。
全部内容验证还包含 deferred/data/最终来源复核，不等同于 Master 呈现。
这组启动墙钟不能与串行 CPU 探针相加，也不能外推为动画吞吐量或输入延迟。

### 9.4 组件缓存决策与下一项分析

11 个 Music 组件有 7 个不同入口。Header 的第二次、Transport 的第二/三次属于 critical，
CompactLibrary 的第二次为 deferred。摘要修复后，3 次重复 critical 编译任务 CPU
每轮合计 **18.20–19.38ms，中位 18.42ms**；1 次 deferred **4.03–4.08ms，中位 4.04ms**。
这是选定重复调用的**编译 CPU 收益上界**，不是可省的 Master 墙钟：来源验证、角色包装、
组合、Scene 安装、模型/input 状态和 GPU 注册仍须执行，两个 worker 也会重叠工作。

**当前决定：暂缓组件缓存。** 当前上界已明显缩小，尚不足以优先引入下列契约改造：

- 组件 id 是内容锁中的 entry role；同源不同挂载点不能复用整份角色锁/候选摘要。
- 每次任务创建的 SourceProvider 实例身份不同；同路径不代表可以替换旧来源上下文。
- 缓存命中须新建 TaskOutput 包装，保留正确来源/角色与原已记账数据的租约；不能重新
  提交已有 retention 的旧输出。共享模板的寿命及预算必须有限且可回收。
- 如以后实施，仅限单个 MasterLoadSession 的不可变模板，按 Catalog/编译实现/模块及
  Provider 上下文、入口/导出、完整闭包、能力和限额确定等价。single-flight 在 owner
  调度层合并使用者，不让有限 worker 相互阻塞；单个使用者取消不能取消其他使用者。
  deferred 的呈现门禁和独立挂载保持有效，失败/取消不得缓存为成功。

后续先分析本轮仍存在的 **EGL 初始化 97.22–97.75ms、首次 Render 91.49–92.61ms**
（各单应用配置的墙钟中位），拆 CPU、驱动调用与提交/等待。Master prepared→installed
约 50–55ms 的观察区间也值得后续拆分，但其中可能包含分步调度等待，不能直接当成
可省 CPU 或合并计入 Render。先给出来源证据和确定方案，再由用户确认后实施。
若之后重新考虑模板缓存，先拆这 18.42ms 中真正可复用的阶段，避免重新哈希/解析闭包
获得缓存键就耗尽收益。

基线证据：`/home/ss/build/prism/validation/owner-cost-fbcc077b6c302d09-20261012T023325Z/`，
文件 `catalog-baseline-result.json`、`captured/catalog-baseline-cost.json`、
`captured/native-catalog-baseline/startup-report.json`。
新轮证据：`/home/ss/build/prism/validation/owner-cost-0b11d2874989d200-20261012T025648Z/REPORT.md`，
完整对比 `catalog-comparison.json`，缓存约束审计 `component-cache-review.md`。
文档在测试后补记；保留冻结源码补丁、构建身份、归档哈希与非 Markdown 输入不变证明。
后续新部署须重新构建绑定完整当前源码指纹。

## 10. D8b4：EGL 与 Preview 首帧来源分析，待用户选方案（2026-10-12）

本批按用户要求只做分项测量、源码分析和方案设计，**没有实施新的生产优化**。
诊断在仓库外的 `tests/probes` 中：以 D8b3 冻结对象/静态库重新链接测试专用 GNU wrap，
原参数转发 EGL、GL 和固定 Skia 调用，同时记录单调墙钟与当前线程 CPU。
不增加 GPU 同步、生产日志或包内测试代码。原 ELF、链接输入与非 Markdown 源码保持一致。
这不是一次新的全量项目构建，也不把诊断通过计作迁移全套或动画性能验收。

### 10.1 测量与归档范围

- 第一轮真实独立 Wayland/V3D compositor：三个原探针 control、三个单应用 wrapped，
  以及一个双应用 wrapped，共 **7 组/8 应用**。均完成原探针生命周期与回收检查，
  事件完整、无丢失、无时钟错误，供电采样均 0x0。
- 第二轮 **4 组/4 应用**：原探针填充私有缓存、wrapped 普通缓存、wrapped 新的私有
  `XDG_CACHE_HOME`、wrapped+strace。供电采样均 0x0。strace 只用于文件/库加载归属，
  它明显扰动计时，不进入性能对照；新缓存目录只有一次观察，不是冷启动分位数。
- 第三轮 **4 组/4 应用**：一个 control、三个测试专用的启动前 EGL client extension
  查询。查询均成功、compositor 回收，**该轮出现当前告警 0x50005/current_flags=5**；
  按用户此前允许继续的明确授权执行。只证明入口行为，不与无告警轮次推导提速。
- 每轮前后全量校验 33 文件；字节数分别 28,331,426、28,332,199、28,331,107。
  单项仅核对声明依赖，计时内无并发哈希，结果回读 WSL 校验。首次 harness 等待了错误
  socket 而失败，0 个应用被测，已回收；修正为 WM 实际的 `wayland-prism-0` 后另起轮次，
  保留失败记录，不计入成功项。

使用私有 tmpfs、私有 HOME/cache；没有清理系统或正式桌面缓存，没有修改正式服务、
Pi 原项目/会话、构建缓存或备份。测量与仍运行的桌面共享硬件，不是独占 GPU 基准。
wrapper 本身有时钟/记录/解析开销，control 用于揭示扰动，不据此假定固定误差。

### 10.2 EGL 首次成本：进程驱动引导优先于重复绑定

以下取第一轮三个单应用 wrapped 的中位数。各项中位不能机械相加还原总区间。

| 首次调用 | 墙钟 ms | 当前 render 线程 CPU ms |
| --- | ---: | ---: |
| eglGetDisplay | 53.970 | 53.721 |
| eglInitialize | 35.313 | 24.160 |
| eglCreateContext | 5.544 | 5.538 |
| eglCreateWindowSurface | 0.318 | 0.199 |
| eglMakeCurrent | 2.385 | 2.383 |

原探针 EGL 区间约 97ms，包住 Context.Open + root Surface.Open；Ganesh 构造单独计时。
strace 与事件时间对齐，确认 `eglGetDisplay` 内读取 GLVND vendor 配置并加载 Mesa EGL、
Gallium、LLVM 等依赖。这说明进程第一次驱动引导是真实来源，**不证明这 54ms 全是
LLVM 初始化、文件读取或动态链接重定位**。双 Host 同进程时一个 GetDisplay 花约 53ms
CPU，另一个约 0.13ms CPU/53ms 墙钟，符合共享首次初始化与等待的解释；生产池使用
独立 `posix_spawn` 进程，不能将这个结果解释为跨 Host 自动共享初始化。

后续非空 MakeCurrent 约 7µs/次，三个应用整个诊断寿命累计各约 0.34–0.38ms。
记录仅含 context 身份，不含完整 draw/read tuple，不能都叫重复空绑定；现有 FBO0 恢复
与 root/popup 切换仍必要。这项当前低于初始化与首帧准备优先级。

第三轮测试在 main 前调用 `eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS)`，不创建
连接、Context、WSI 或可见窗口。三个结果非空；之后 GetDisplay 为 0.118–0.202ms。
但查询自身花 132.1–133.8ms 墙钟，且该轮有当前欠压，不能将约 54ms 与约 0.2ms 的
跨轮差值宣称为净收益。它提供一个受支持的进程库准备入口，成本被前移，仍需完整计入
worker 准备时间与驻留内存；query 成功不等于 GPU/窗口已经 Ready。

### 10.3 首次 Render 属于 Preview，主要是首次管线准备

Music 的第一次 root Render 是 **Preview**，不是 Master。Scene 构建、字体注册/Ganesh
构造、提前图片上传及 EGL 均在此区间外；`RasterRenderer::Replay` 的名字不表示这里
退回 CPU 画面，它向 GPU SkCanvas 重放。三个单应用 wrapped 的中位数：

| 区间/调用合计 | 墙钟 ms | 当前 render 线程 CPU ms |
| --- | ---: | ---: |
| 首次 GlesRenderer::Render | 93.453 | 89.559 |
| Replay | 7.176 | 7.173 |
| flushAndSubmit | 84.381 | 80.562 |
| 其中 flushSurfaces | 84.371 | 80.551 |
| 其中 GL Compile + Link，36 + 18 次 | 37.827 | 37.468 |
| 其中 submitToGpu | 0.0047 | 0.0037 |

这些是**嵌套区间，不相加**。Render 的 CPU 与墙钟接近，主要是在 render 线程上做工作，
不能称为 93ms GPU 执行。默认 flushAndSubmit 不请求 CPU 等待 GPU 完成，submitToGpu
短也不等于 GPU 在几微秒内完成。首帧没有新增或观察到 glFinish 等待。

flushSurfaces 扣除 Compile/Link 后约 43.084ms CPU 仍包含 Ganesh 准备、生成/翻译、
状态安装和其他驱动调用，尚未逐项拆解，不能统称为 SkSL 编译。

普通私有缓存下第二轮首帧 93.281ms/89.674ms CPU；仅给 native 应用换新的私有缓存目录
后为 **242.716ms/239.084ms CPU**，Compile/Link 合计约 107.20ms CPU，调用次数仍相同。
首次原探针填充空私有缓存也约 242ms。这支持已有 Mesa/native 磁盘缓存影响首帧，不能
称当前完全没有 shader 缓存，也不能将 243→93ms 当作尚未实施的 Skia 缓存收益。

### 10.4 供用户确认的方案

**A. 每个空闲 Host 显式准备驱动库。** 在已有 CPU frontend 预热之外增加可选的进程
驱动准备阶段，可先限于上面的 client-extension 查询；生产不用 constructor 或硬编码
dlopen Mesa/LLVM。每个 spawn 后的 Host 自己执行、计入准备耗时，失败保留正常冷路径，
不冒充 RenderReady，不转移 Context 线程所有权。目标是将进程第一次驱动引导移出
请求关键路径，不消除 CPU，也不保证省下整个 97ms。需要对独立进程池准备/补充、
驻留 PSS、请求延迟、退出与冷启动回落做对照。

**B. 提前派发 Master 纯 CPU 准备。** 当前 `UiSubmitted` 在 Preview 成功 pixels 提交后
才派发 Master；可前移到 `InstallPreview` 验证 **SDK Scene 安装事务 Committed 后**，
与尚未完成的 EGL/Render 重叠。不要将这个 commit 与 Wayland buffer commit 混淆：
当前在成功像素提交反馈回到 owner 后派发。不能在 Preview 安装 Pending 时调用现有 BeginUiLoad，因为它会
丢弃旧安装并清理预载图片。候选还会一并提前 Feedback 模板任务，须明确这部分工作。
本轮单应用 Master queued→prepared 约 47–49ms；它是重叠窗口的线索，不是保证可省
墙钟，也不与 97ms/93ms 累加。Master 安装仍等 Preview 真实 presented，deferred 仍等
MasterPresented；Scene、GPU、业务 create、绑定和输入仍按现有责任线程执行。
保留来源/预算/代数/取消、调用者控制优先与失败呈现语义；同时检查 Preview 延迟、
Master 延迟、CPU 总量与响应，防止多 worker 与首帧驱动 CPU 竞争。

**C. 有限 Skia shader 缓存。** 当前 MakeGL 没有设置 PersistentCache；context 自带的
runtime ProgramCache 已存在，但不能跨新 context/进程。固定 Skia 中 GLSL 缓存命中
绕过 SkSL→GLSL，仍 Compile/Link；GL program binary 命中且校验成功才可跳过源码
Compile/Link。实际 binary capability 尚未记录，不能凭 V3D 名称承诺可用；即使命中
也仍执行必要 emitAndInstallProcs。首次 miss 仍编译并付 store 成本，不承诺省掉 84ms。
若选择此项，先核实 capability，再用官方缓存接口区分 source/binary hit，明确容量、
寿命、并发、坏条目回源；按固定 Skia 构建/后端/驱动环境内容身份隔离，不增加产品版本。
仅做进程内缓存不能自动获得独立应用启动复用。

**D. 安装链与图片派生结果复用，后续另拆。** D8b3 prepared→installed 的 50–55ms
是墙钟区间，分步预算是每轮上限，不是固定 50ms sleep。源码发现 critical Artwork 与
CompactArtwork 各引用相同三张 256×256 PNG，但新 Provider 身份使它们成为六次独立
请求/解码/注册/上传，RGBA 合计 1.5MiB。可以考虑按已验证内容与解码契约共享像素结果，
保留原 ResourceRef/Provider 来源身份和预算；不能直接删 provider_instance 或按路径
去重。还可拆准备/解码/链接等依赖，保留最终 GPU ACK 安装门禁。实际节省尚未计时，
不得把整个 50–55ms 当作缓存收益。组件模板缓存继续暂缓。

建议先选范围较小的 A，再单独做 B 的 Preview/Master 双指标对照；C 在明确 capability
与命中类型后单独决策，D 再拆分。**A/B 是前移或重叠工作，C/D 才争取减少重复工作；
全部仍待用户确认，当前没有实施。** 本轮定位启动冷路径，不证明稳态动画性能已改善。

### 10.5 证据索引

- 主轮与独立复核：`/home/ss/build/prism/validation/gpu-cost-7147813ea95874df-20261012T032014Z/REPORT.md`，
  离线汇总 `cost-analysis.json`、审查 `egl-cost-review.md` / `first-render-review.md`。
- 缓存/系统调用：`/home/ss/build/prism/validation/gpu-cost-7147813ea95874df-20261012T032459Z/`，
  含回读原始结果、trace 和对齐的 `egl-getdisplay-trace.txt`。
- 入口实验（有当前电源告警）：`/home/ss/build/prism/validation/gpu-cost-926ae22fb85ec631-20261012T033252Z/`。
- 错误 socket 失败轮：`/home/ss/build/prism/validation/gpu-cost-7147813ea95874df-20261012T031853Z/`。

各轮保存诊断源码、链接输入/命令、独立诊断身份、payload 校验与归档。生产输入沿用
D8b3 冻结指纹 `0b11d2874989d20016bee9c8023f3ebf85825c8e76ae6a94b612cd63d1ccba22`；
不将补记后的全文档指纹冒充本次编译。后续生产实施仍需重新构建绑定完整当前源码。

## 11. D8b5：用户确认 A/B，驱动库准备与 Master 提前派发（2026-10-12）

用户确认实施第 10 节 A/B，C 单独讨论。以下契约已实现并完成 WSL 构建、Pi 专项验证；
启动对照的环境与成本边界见 11.4–11.6，不将交叉编译或混合电源样本当作性能验收。

### 11.1 A：显式可选准备

新增 `AppHost::PrepareDriver()`：仅在最终进程的 FrontendReady、未绑定且未失败/关闭
时调用。通过平台接口进行 EGL client-extension 查询，不建 Wayland 连接、EGL Display、
Context、WSI、Ganesh、窗口或应用资源。不使用 constructor、硬编码库名或 GPU 状态继承。
同 Host 首次尝试后保存成功/不可用结果，不重复查询；拒绝状态不产生尝试。

生产 worker 在 PrepareFrontend 成功后尝试，再发送 WorkerReady；原 preparation_ns
覆盖字体/SDK与驱动库两段。可选查询失败不调用 Fail，Ready 仍只证明 CPU frontend
可用，后续真实 EGL 初始化保留原冷路径。直接 Bind 不隐式尝试；每个独立 worker 自己
准备，Context 创建/使用/回收继续归 render owner。

HostStartupStats 区分 driver_prepare_us、driver_preparation_attempted 和
driver_preparation_ready；查询耗时与请求后的 EGL 耗时分开，不能只报缩短的后者。
本批不扩大池容量，需同时报告生产独立进程的准备时间、idle PSS、请求延迟与补池成本。

### 11.2 B：先完成 Preview 事务，再派发纯任务

InstallPreview 仅在 AdvanceUiInstall 返回 Committed、Scene 和不可变绘制包已发布后，
记录 preview_installed_ns 并派发 Master/Feedback 纯 CPU 准备。Pending、失败或取消不
开启下一 UiLoad，避免 BeginUiLoad 撤销 Preview 事务/预载资源。UiSubmitted 只记录
真实成功 pixels 提交，不重复派发或伪造提交/呈现时点。

Master 候选完成仍经过 Preview 真实 presented 门禁再安装，业务模块加载/create、
GPU/Scene/输入采用保持原责任线程，deferred 仍等 MasterPresented。提前派发/取结果
时产生的异常或拒绝可暂存，释放新 Master/共享面板准备任务，保留 Preview 的 live Scene
和待呈现绘制包；过呈现门禁后才进入原 Fail 路径，无 Preview 包仍立即失败。
控制 FD 优先、来源复核、预算、代数、取消/关闭与旧结果拒绝保持有效。

直接 Host 探针同步迁移顺序断言：PreviewInstalled ≤ MasterQueued ≤ PreviewSubmitted，
PreviewPresented ≤ MasterInstalled，MasterPrepared ≤ MasterInstalled ≤ MasterSubmitted
≤ MasterPresented。前者是 owner 观察关系，不等于原始 GPU/工作线程执行时间。
预热组现在同时执行 PrepareFrontend/PrepareDriver，旧基线只准备 CPU frontend；
对照必须保留准备成本和总 CPU，不能把移出请求前的工作叫消除。

### 11.3 验证计划与冻结对照

新增 query 边界与提前派发/失败门禁测试放在 tests，不安装或进入 deb。实际冷 GPU、
提前 Master、无 Preview、控制优先、取消、坏来源/图片/共享面板由真实 Wayland/V3D
Host 与 Notepad 测试验证；测试包装不替代原生图形验证。

WSL 构建前已根据 D8b3 build.json/ELF 哈希冻结旧 launcher/Host/WM/探针和 share 资源，
位于 `/home/ss/build/prism/validation/d8b5-tooling/baseline-frozen/`。旧轮只读冻结副本，
不冒用正在修改的源码身份；与 WSL 新构建并行取样。启动/独立池的填缓存 prime 单独
记录，不混入后续中位；正式桌面共享硬件和当前电源状态继续记录。
新旧都有整轮前后全量校验，单项只验证依赖，采样时不并发哈希；不替换正式服务。
本批对照同时包含 A/B，不能将总体差值独立归功某一项，不外推稳态动画 FPS。

### 11.4 已完成的验证

WSL GCC14 ARM64 构建完成全部目标，记录 **256 ELF**；本轮使用增量编译/链接，
不是重新从零构建 Skia。构建绑定未提交工作区的完整指纹
`6b9c3d5f654d2a510d50dd069ad2f1f5591790b7394a52e62c82c1dcb5160120`，
基于 `e683516`，不以 HEAD 单独代表本轮代码。旧基线为构建前冻结的 D8b3 指纹
`0b11d2874989d20016bee9c8023f3ebf85825c8e76ae6a94b612cd63d1ccba22`。

Pi **17/17 专项条目通过**，其中 13 个 CPU/SDK 测试、真实 Wayland/V3D Host
19 场景、Notepad 4 场景及两个启动成本探针。新增 query 测试覆盖四类生命周期/
可选失败边界；新增提前派发测试覆盖 11 个场景，包含分段 Pending、PNG 保活、
控制优先、Master/Feedback 队列拒绝与异步失败、三种请求异常、取消和租约归零。
query 失败由独立测试包装注入；真实冷 EGL、呈现、输入和关闭由原生探针执行，
不声称包装本身验证了硬件故障回退。

新旧每份载荷各完成直接 Host **7 组/8 应用**与生产池 **6 组/6 应用**计时；
各自另有两组 prime，不混入中位。旧基线与 WSL 构建并行，Pi 计时不并发哈希。
旧轮 **37 文件/30,930,014 字节**、新轮 **190 文件/136,439,669 字节**前后全量
哈希一致，单项只核对依赖；私有 WM、launcher 和 worker 均回收，证据回读 WSL。
规范检查 **592 生产/246 测试**通过，最大生产文件 687 行，`git diff --check` 通过。

这是相关专项通过，不是旧迁移 31/32 的全套重跑、实体屏视觉或动画 FPS 验收。
文档在执行后补记，另存冻结源码重建与非 Markdown 输入不变证明；新部署仍须重新
绑定完整当前源码指纹。正式服务、Pi 原项目/缓存/会话和 Windows 备份未修改。

### 11.5 顺序证据与准备成本

以下为排除 prime 后的小样本中位，单位 ms。旧 warm direct 只准备 CPU frontend，
新 warm direct 同时准备驱动；请求时间不包含请求前准备，不能只看请求缩短量。

| 指标 | 旧冻结基线 | A/B 实现后 |
| --- | ---: | ---: |
| direct cold 单应用：请求→Preview / Master | 559.69 / 856.62 | 233.56 / 337.27 |
| direct warm 单应用：请求→Preview / Master | 267.31 / 438.98 | 224.33 / 333.46 |
| direct warm：总准备 / 其中驱动查询 | 22.13 / 未记录 | 68.15 / 54.40 |
| direct cold：Master queued 提前 Preview submit | -0.003 | 201.02 |
| direct cold：Master prepared 提前 Preview submit | -120.89 | 153.90 |
| 生产 assigned worker：准备时间 | 13.11–13.25 | 67.90–68.47 |
| 生产待命 worker：PSS，KiB | 4,718 | 19,776 |

负提前量表示发生在 submit 之后。新 MasterQueued 紧随 Preview Scene commit，
单应用约 0.004ms 后；真实探针同时验证 PreviewPresented ≤ MasterInstalled 和
MasterPresented 后才解锁 deferred。说明提前准备与呈现门禁确实生效。
这里只证明执行顺序；不同轮次的 EGL/Render/CPU 同时受环境影响，不能把上表的
总体缩短量独立归因 A 或 B。

待命 PSS 约 **4.61 → 19.31 MiB**，增加约 **14.70 MiB/worker**。这是进程驻留
代价，包含共享库分摊，不等同新增私有堆；本轮未扩大池容量。直接 warm 整组进程
CPU 中位 892.30 → 809.81ms，但该值还包含准备、最终内容验证和关闭，不能解释为
渲染 CPU 或 GPU 执行时间。A 将工作提前，不消除驱动加载成本，也不预编译 shader。

### 11.6 生产池异常样本分析与下一轮边界

生产池 IPC Preview/BackendReady 混合中位如下；Ready 是业务生命周期，不是
MasterPresented。旧 harness 的 elapsed 还包含 Ready 后强制 PSS 采样，不用于这张表。

| 配置 | 旧 Preview / Ready | 新 Preview / Ready |
| --- | ---: | ---: |
| pool0 | 279.31 / 350.46 | 321.86 / 362.72 |
| pool1 | 260.40 / 320.62 | 410.87 / 514.57 |

不能据此称生产预热提速，也不能认定代码退化。新 pool1 前两项的电源端点均为
`0x50005`，Preview 约 411ms、Ready 约 515ms、会话 CPU 820–830ms；第三项
前后 `0x50000/current_flags=0` 为 **218.97 / 266.09ms、CPU 430ms**。同一轮
pool0 的无当前告警样本为 **275.69 / 323.76ms、CPU 410ms**。只有一对无当前
告警样本，且端点 1800MHz 不代表整个测量区间频率，不能推导稳定收益比例。
新旧计时轮都有当前告警变化；按用户既有授权仅在私有 RAM 运行，不修改全局门禁。

源码和日志还确认补池与活动应用首帧重叠：Maintain 分配已有 worker 后同轮 Spawn，
随后 Flush Bind；三个补池 worker 均在 FirstPresented 前 Ready，准备分别为
104.9 / 99.8 / 77.5ms。它是确实存在的竞争来源，但会话 CPU 含 WM、launcher、
活动与补池 worker，现有数据不能将全部差值归因于驱动查询。B 在 direct/pool 共用
同一派发路径，没有发现生命周期或 pool 特有回退，因此本批保留 A/B，不据混合
样本另改补池策略。若稳定条件下仍争用，先独立测量再讨论延后补池。

C（有限 Skia shader cache）仍待讨论，未实施；组件缓存、安装链复用与稳态动画优化
也未扩展。主证据与逐样本电源、准备、身份和成本：

- 旧轮：`/home/ss/build/prism/validation/startup-base-0b11d2874989d200-20261012T040104Z/`。
- 新轮：`/home/ss/build/prism/validation/owner-cost-6b9c3d5f654d2a51-20261012T040453Z/REPORT.md`。
- 新轮 `comparison.json` / `comparison.md` 保留中位、逐样本、prime 与口径；
  `captured-sha256.json` 绑定回读原始记录，不用派生报告代替目标执行结果。

## 12. D8b6：完整启动链耗时与下一项决策（2026-10-12）

用户要求继续“测量耗时 → 来源分析 → 方案确认 → 实施与复测”。本轮仅诊断，沿用
D8b5 冻结生产输入；没有修改生产行为、实现 C 或重新执行全部功能套件。

### 12.1 测量范围与身份

- 直接 Host：加载并发 1/2 × cold/warm × 单/双应用 × 三轮，**24 组/36 应用**。
- 生产 launcher：会话加载并发 1/2 × pool0/pool=应用数 × 单/双应用 × 三轮，
  **24 组/36 应用**。每个应用在独立最终进程执行 A/B；日志记录准备、补池与 PID 身份。
- 分项：2 workers 单应用 cold/warm 各三对 control/wrapped，加 cold/warm 双应用
  wrapped，**14 组/16 应用**。控制 ELF 未插桩；诊断 ELF 仅在 WSL 重链接测试包装。
- 合计计时 **62 组/88 应用**，另三个独立 prime，不混入中位；响应/取消辅助检查单列。

生产身份仍为 D8b5 `6b9c3d5f654d2a510d50dd069ad2f1f5591790b7394a52e62c82c1dcb5160120`，
基于 `e683516` 的未提交工作区。复核 1,163 个非 Markdown 输入及冻结暂存文件，
沿用既有已验证 ELF，不冒用补记文档后的当前全文指纹，也不声称新全量构建。
诊断源码/编译参数/原始对象与库哈希/最终 ELF 单独归档；固定 Skia 的私有能力读取
使用其实际编译宏，不进入生产依赖或包。GNU wrap 重定位与最终 ELF 调用点均核对，
PNG inspect/decode 经函数指针进入，原生事件另确认实际命中。

两轮分别 **37 文件/30,868,181 字节**、**38 文件/44,301,181 字节**前后全量校验
一致，单项只校验依赖。全部私有 compositor/launcher/worker 回收，证据回读 WSL；
没有在 Pi 计时中并发哈希。WSL 包装构建与 Pi 主矩阵并行，两个 Pi 计时轮串行。

主矩阵 direct 24 组端点均 `0x50000/current_flags=0`；pool 22 组为 0→0，另
各一组 0→5、5→0。分项 13 组为 0→0，最后 warm 双应用为 0→5。原始异常样本
完整保留、单独分层，不混入无当前告警摘要；端点无告警也不是全区间频率保证。
按用户既有私有 RAM 授权继续，没有调整全局电源门禁或正式服务。

### 12.2 完整流程：请求时间与进程时间分开

以下均为无当前告警端点的小样本中位，单位 ms。Direct 选 2 workers/单应用；
生产 pool 选 active_limit=2/单应用，各三组。所有派生阶段先逐样本计算再取中位，
不将多个中位相加当成实测总时间。

| Direct 路径 | cold | warm（SDK + 驱动已准备） |
| --- | ---: | ---: |
| 新进程调用→应用请求前导 | 57.18 | 125.37 |
| 应用请求→Preview 实际呈现 | 230.92 | 161.81 |
| 应用请求→Master 实际呈现 | 336.03 | 269.85 |
| 应用请求→deferred 安装完成 | 397.05 | 329.82 |
| 应用请求→内容完成后的可见复验帧 | 433.29 | 373.01 |
| Close | 39.67 | 39.71 |

完整进程起点的直接计算显示，单应用 process→Preview 冷/预准备都约 286–289ms，
process→Master 都约 393–394ms。A 将约 68ms 准备放到请求前；对真正已待命的进程
有价值，不意味着临时新建进程时这份工作被消除。前导含 exec、真实包及测试所需
两份 dark/light Theme 加载，不等于生产 launcher 每个应用都会重复的成本。

生产单应用 pool0 的 IPC→Assigned/Preview/BackendReady 为 **82.21 / 282.08 /
330.03ms**；已有 pool1 为 **1.09 / 222.70 / 264.24ms**。会话 CPU 约 **410 →
440ms**，仍包含 WM、launcher 和补池；不能称预热减少总 CPU。生产 IPC FirstPresented
表示 Preview，BackendReady 不表示 Master 呈现，不能与 direct 的 Master 列混用。

### 12.3 串行阶段与并行等待

Direct 2 workers 单应用：Master Queue→Prepared 约 **44.8–47.3ms**，已经大部分
与 Preview 首屏重叠。Prepared→Installed 的 **164.9–215.9ms** 包含仍待 Preview
呈现的 **108.3–159.7ms**；不能将这段时间称为布局或安装 CPU。
按 `max(MasterPrepared, PreviewPresented) → MasterInstalled` 计算的后续窗口约
**55.2–56.0ms**，再到 MasterSubmitted 约 **49.9–50.0ms**。两段仍是墙钟，包含
图片解码/上传 ACK、分段安装、快照与 render 调度；分项包装用于继续归属。

首 Preview Render 约 **92–93ms**，warm 后 EGL 仍约 **46–49ms**。新增并发不保证
更快：双应用共享 GPU/CPU，生产补池也与首帧重叠。无当前告警的 active2 双应用
pool2 中位 Preview/Ready 约 **368.1 / 451.8ms**（两组四应用），pool0 约 **382.3 /
453.8ms**（三组六应用）；样本数、顺序和并发成本不同，不能据此调整池/预算策略。

延迟内容完成后，探针另切换主题验证当前可见帧；隐藏 Library 并未因此绘制。这一步
以及约 40ms Close 不属于用户首次看到 Master 的要求。整个过程 CPU、owner CPU、
render 线程 CPU、poll 等待与 GPU 执行不能互相替代。原始记录保存所有阶段和计数。

### 12.4 分项来源与待确认方案

测试专用 EGL/Skia/GL 包装与图片/安装包装均实际执行，未新增 glFinish、readback、
shader 预编译或缓存设置。实际驱动报告一个 program binary format **0x875f**，
固定 Skia 的最终 binary/parameter 能力均为 true，策略为 BackendBinary，
`PersistentCache` 仍为空。这里只确认入口能力；未进行二进制存取或跨进程命中实验，
不能据此承诺净收益。

以下为三个单应用 wrapped 样本的中位，单位 ms。同线程实际嵌套区间逐次扣除，
program、转换、编译/链接均包含于 Render/flush，不能把各行相加。

| 首 Preview 阶段 | cold | warm |
| --- | ---: | ---: |
| Render 墙钟 / CPU | 93.738 / 90.005 | 93.301 / 89.658 |
| flush CPU | 81.394 | 81.137 |
| CreateProgram CPU | 58.124 | 57.889 |
| driver CompileShader / LinkProgram CPU | 15.771 / 21.729 | 15.502 / 21.719 |
| program 内 GLSL 缓存可触及的 CPU 上界 | 16.696 | 16.618 |
| program 内 binary 缓存可触及的 CPU 上界 | 53.462 | 53.184 |
| 扣除 program 后其余 flush CPU | 23.222 | 23.226 |

GLSL 上界只含 program 内实际转换/生成，不包含 Render 内 program 外的 SkSL；binary
上界包含 GLSL 上界，二者不相加。它们尚未扣除查找、读取、装载验证、提取/写入、
miss 和失效成本，不能解释为可节省的启动墙钟。其余 flush 内仍有约 17.6ms CPU 未归因，
不能统称 shader 工作。后续帧也不是全部免编译：单应用每种 cold/warm 的 18 个后续
Render 中，均有 6 帧构造 program；帧中位为零只说明多数帧没有该工作。

全部 10 次已有 `glFinish` 均在相应线程最后一次 Render 后，Render 内没有记录到；
单应用 6 次均晚于内容复验，约 **18.3–20.4ms 墙钟 / 0.073–0.077ms CPU**。
时序与 Close 释放 GrDirectContext 的析构同步源码一致，未包装析构函数，不能声称
调用栈已证实。它不属于首 Preview Render，却属于完整关闭成本。

安装分项显示，单应用 Master StartInstall→Committed 为 **52.1–53.5ms 墙钟**，
Advance 累计 CPU 为 **12.0–12.8ms**。六张图片解码全部完成后，首上传仍等约 16ms；
该等待被 render owner 正在执行的前一 Render 覆盖，不是固定 sleep 或 ACK 通道空转。
全部上传的最后 ACK→Link 约 **0.10ms**，本轮没有依据再改事件通道。
包装没有 UI/packet 代数，不能认定前一 Render 是不必要的 Preview。

Master 六张图片只有三个内容摘要，其内部重复解码约 **7.2–8.3ms CPU**；保留 Preview
已解码的 cover 后，Master 可重复工作约 **9.9–11.2ms CPU**；整个十次图片请求的重复
解码约 **17.0–18.1ms CPU**。这些跨 worker CPU 已部分藏在渲染间隙，不能把它们直接
换算成启动墙钟收益；Provider 身份、来源锁、generation、预算与上传 ACK 仍须保留。

**建议下一项：C 的有限测试实验，先经用户确认。** 用固定官方 Skia PersistentCache
独立对照无缓存、GLSL 缓存和 backend binary 缓存；验证冷 miss、同进程新 Context、
跨新进程 hit，以及拒绝/损坏回退。分别记录查找/读取/写入、ProgramBinary 装载和状态
校验、请求与进程起点的 Preview/Master、进程 CPU、PSS、条目/字节。保留同等 Mesa
cache 条件，不清正式 cache，不增加 glFinish/readback；使用有限容量和由实际 Skia/
驱动/设备身份形成的 namespace，不增加产品/API 版本。先判断真实往返与净收益，
再决定生产接入范围。现阶段只观察到 binary 能力，没有实现该实验或生产 cache。
固定 Skia 的 binary 拒绝可回退源码；cached GLSL 编译/链接失败则可能直接失败，
不能宣称任意坏缓存都会自动恢复。实验需在外层先校验条目长度、key、身份和内容哈希，
坏条目作为 miss；语义拒绝及恢复策略单列验证，结果不足时不进入生产。
实验实现还须遵守已读官方源码的接口条件：PersistentCache 指针不拥有对象，需活到
全部 GrDirectContext 析构后；load/store 是 program 构造中的同步回调，留存/异步保存
key/data 必须复制。GLSL 对照显式使用 BackendSource；binary 冷 miss 有 retrievable
hint、长度查询、GetProgramBinary 和序列化/store 的额外工作，长度为零不会自动存 GLSL。
分别统计 blob 命中与驱动真正接受 binary，复用已有状态检查，不添加额外 GL 查询。
新 Context 指重新建立不共享的 EGLContext 和 GrDirectContext，保留当前默认 runtime
program cache，避免把同 Context 的内存命中当成 persistent hit。各对照使用相同
Mesa seed 的独立私有副本并交替顺序，避免前一模式预热后一模式；cold 只表示空
Prism cache，不是空 OS page cache。保留正常 Close 同步。缓存预算只约束自身持有
数据，不能保证 Skia/driver 提取 binary 的临时峰值；仍须实测 PSS。

配对控制保留插桩扰动：cold/warm 的 first Render 差值中位约 **+1.51 / +1.27ms**，
request→Master 差值中位约 **+3.86 / +3.38ms**，单对差值仍波动。以未插桩主矩阵
描述完整流程，wrapped 只用来拆来源；不将二者当成精确等价或从分项推算净提速。

后续候选按来源收窄：当前 Link/SceneConstruction 等全图 ACK 后才开始，可考虑将
不依赖 GPU 的 Link/Construct/ImageReady 前移到等待期间，精确 ACK 后才 Commit；
本轮 Link→Commit 开始约 **8–9ms 墙钟**是这项窄改的理论重叠上界，基本不减少 CPU。
进一步拆 PrepareDetached 还需最终 revision/theme/binding 重验，宜另案讨论。
图片解码复用排在后续，组件缓存、增加 worker/池、提前 GPU 提交均不据本轮直接实施。

### 12.5 证据

- 主矩阵：`/home/ss/build/prism/validation/flow-cost-8da769585237f5a5-20261012T042919Z/`，
  `flow-analysis.json/md` 保存完整阶段、逐样本、prime 和电源分层。
- 分项：`/home/ss/build/prism/validation/flow-cost-8cabb1b5a0eb1f02-20261012T043114Z/`，
  `gpu-detail-analysis.json/md`、`install-analysis.json/md` 保存 GPU/安装归属，另有
  原始事件、控制对照、诊断构建/调用点与 SDK 身份。
- 仓库外诊断工具：`/home/ss/build/prism/validation/d8b6-tooling/`。

这轮不是新实体屏视觉、动画 FPS 或全历史回归验收。下一生产方案等待用户确认，
正式服务、原项目/构建缓存/会话与 Windows 备份保持原状。

## 13. D8b7：有限 Skia shader 缓存实验（2026-10-12）

用户确认 C 后完成独立实验。本节记录的是测试包装的实际结果，生产尚未接入
PersistentCache；不将 D8b6 的候选工作上界作为本轮收益。

### 13.1 身份、隔离与门槛

沿用 D8b5 冻结生产输入 `6b9c3d5f654d2a510d50dd069ad2f1f5591790b7394a52e62c82c1dcb5160120`。
WSL GCC14 ARM64 对原 probe 对象/静态库重新链接测试包装，没有修改生产源码、官方
Skia 或正式包。诊断 ELF 未 strip SHA256 为
`3a3b22c75f2a3937c0e2d84e7e1d41bc4196d2bc8db8693a44728b92fcddb96a`，目标 strip 后
身份以 snapshot 为准。最终 MakeGL 包装及 options 重载调用点已核对，私有 caps 使用
固定 Skia 的实际编译宏。用户既有私有 RAM 授权有效，没有改全局供电门禁。

测试缓存通过官方 `GrContextOptions::PersistentCache` 接口，在测试 MakeGL 包装中
选择 none / BackendSource（GLSL）/ BackendBinary。namespace 包含固定 SDK 构建、
渲染选项、实际 Pi 驱动包/库哈希及当前 kernel/DRM 元数据，mode 独立隔离；本实验没有
采集精确 GPU 型号/修订，生产 namespace 的身份契约仍待明确。缓存对象覆盖所有 Context
析构；load/store 复制 key/data、隔离异常，校验长度/namespace/key/内容摘要再返回。
单条 payload ≤1MiB、key ≤64KiB、≤128 条、文件总计 ≤8MiB，临时写入也计预算；
满额拒绝写入，不淘汰。文件只在 tmpfs，不声明断电/重启后的持久性。

一次 original prime 建立私有 Mesa seed；每个后续进程从相同 seed 复制独立目录，
模式顺序在三轮间调整，复制/哈希/故障构造在子进程计时之外。Mesa single-file 模式与
8M 配置在所有对照一致，实际大小仍保存 inventory，不把环境值称为硬内存上限。
没有清正式缓存或 OS page cache；观测器没有额外插入 GL 查询、同步或 readback。
缓存路径自身由 Skia 执行 binary 长度查询、提取及原有 link 校验，成本均计入。

实际完成 **28 组/31 应用**，另 **1 组/1 应用 prime**：

- 三模式 × miss/跨进程 hit ×三轮，18 组；另三个未插桩 original 控制。
- 三模式各一组同进程两次启动，6 应用；每次确实重新创建不共享的 EGLContext 和
  GrDirectContext，handle 允许复用，不能只以指针不同作为证明。
- binary 的截断、错误 namespace、超长文件和驱动拒绝四组独立故障。

全部原生 Music Preview/Master/deferred、呈现顺序、cache/event 完整性及 lease/进程
回收通过。所有组供电端点均读取成功、`0x50000/current_flags=0`；不代表全区间
频率/电源保证。主轮约 20.1s，**35 文件/28,436,920 字节**整轮前后相同，单项只核对
依赖。没有 Pi 计时中并发哈希；WSL 复核 1,163 个非 Markdown 生产输入仍相同。

### 13.2 新进程结果：收益与 miss 代价

以下为 cold Host、2 CPU workers、单应用、各三次的中位，单位 ms；每次先单独算
阶段，再汇总。none 的 miss/hit 只是两个配对位置，均不启用 Prism 缓存。
进程起点含原 probe 的包/两份主题加载；请求时间不含此前前导。

| 模式 / 路径 | 请求→Preview | 请求→Master | 新进程→Master | 首 Render 墙钟 / CPU |
| --- | ---: | ---: | ---: | ---: |
| none / hit 位置对照 | 231.10 | 337.65 | 394.06 | 91.18 / 87.61 |
| GLSL / miss | 242.52 | 350.92 | 407.05 | 98.81 / 95.19 |
| GLSL / hit | 220.59 | 322.77 | 379.11 | 79.33 / 75.74 |
| binary / miss | 241.45 | 351.01 | 407.68 | 100.82 / 97.18 |
| binary / hit | 217.63 | 320.47 | 376.79 | 77.45 / 73.89 |

同时保留每轮与对应 none 的配对差值，不能用“两个中位相减”代替配对估计：
GLSL/binary hit 的 Preview 改善中位分别 **4.78/6.47ms**，Master **10.71/9.28ms**，
首 Render CPU **12.39/13.41ms**。binary 的某一轮 Preview/Master 反而变慢约
22.2/16.0ms，虽然端点无当前告警；仍不能宣称稳定启动优势。
GLSL 的三轮 Preview 改善为 3.52–12.63ms，binary 为 -22.18–14.91ms。

冷 miss 也有成本：GLSL/binary 相对同轮 none 的首 Render CPU 增量中位约
**7.14/9.13ms**，请求→Preview 增量约 **7.34/7.24ms**。文件查找、提取、序列化
及同步写入都必须计入，不能只展示 hit。

### 13.3 为什么 binary 没有省下候选的 53ms

以下为 hit 对照中位，均是同线程实际嵌套范围；CPU 行不能相加：

| 首 Render CPU 来源 | none | GLSL hit | binary hit |
| --- | ---: | ---: | ---: |
| 整个 Render | 87.61 | 75.74 | 73.89 |
| CreateProgram 并集 | 57.09 | 42.14 | 24.81 |
| Render 中 program 之外 | 30.51 | 33.59 | 49.08 |
| program 之外 CompileShader | 0.03 | 0.03 | 15.23 |
| ProgramBinary 装载 | 0 | 0 | 18.51 |

binary 首帧的 17 个缓存 program 均由驱动接受，整个生命周期 24/24 接受、没有拒绝
回退。但正常三模式都还有 program 外的两次 CompileShader/一次 LinkProgram，binary
在这些调用上的 CPU 更高；不是 binary 新增了调用，也不能据此认定隐式回退。
固定 Skia 的 createCopyProgram/createMipmapProgram 直接编译辅助 shader、只在当前
GrGLGpu 内保留，是绕过 PersistentCache 的源码候选；当前没有函数级栈证据确认归属。
首次编译器初始化可能改了成本落点，但仍是假设，不把它写成 LLVM/driver 已定位事实。

因此只确认 program 内工作显著减少，**整帧净改善约 12–14ms CPU**。binary 装载及
program 外工作消耗了不少收益；此前约 53ms 是可触及工作的上界，不是可消除的净成本。
GLSL 模式最终 binary capability=false 是官方 BackendSource 策略的正常结果。

### 13.4 缓存成本、异常与边界

| 整个单应用生命周期 | GLSL | binary |
| --- | ---: | ---: |
| 条目数 / 总文件字节 | 24 / 50,328 | 24 / 190,300 |
| hit 的 load CPU | 2.99ms | 4.06ms |
| miss 的 load / store CPU | 1.67 / 6.21ms | 1.63 / 7.57ms |
| hit 的最大自持临时字节 | 9,700 | 25,236 |
| hit 最后 pre-Close 的进程 PSS | 55,132KiB | 53,796KiB |

none hit 的对应 PSS 为 55,793KiB。这些是进程末次采样，不是 cache 私有堆、GPU
内存或精确峰值；缓存预算不限制 Skia 在 store 前提取 binary 的临时分配，也不限制
返回 SkData 的寿命。getrusage peak RSS、逐阶段 PSS 和 CPU 明细保存在 JSON。
同进程两个 iteration 的缓存 DTO 为进程总计，不能相加当两份工作。

截断/错误 namespace 均拒绝 24 项后重新生成；超长文件拒绝 1 项、其余 23 项命中。
故障 format=0 只作用于独立用例的第一次 ProgramBinary：实际同一线程/program 的
link status 0 → Rejected → CompileShader → LinkProgram → status 1，真实 Music
生命周期通过。没有新增查询、手动清 GL error 或伪造成功。故障不进入性能摘要。
这是 binary 的恢复证据，不扩展成“语义错误的 cached GLSL 必然自动冷重试”。

### 13.5 决策：保留实验，暂缓生产接入

实验候选中 GLSL 更简单：两种命中都省 CPU，binary 相对 GLSL 的
首 Render 中位额外优势约 2ms，却使用约 3.8 倍文件字节、更多装载 CPU；本轮整体
启动没有稳定优势。binary 暂留实验候选，不直接增加生产复杂度。

如果后续重新评估 C1，候选契约为：缓存 provider 与 Skia adapter 分层，后端以接口取得
opaque key/blob；渲染线程优先只查已准备的有界内存，预加载/写回由独立缓存层负责，
未就绪或满额按 miss 继续，不让首屏等待写盘。必须保留实际 SDK/驱动/设备/options
namespace、精确内容校验、Context 生命周期、关闭清理与停用回退；缓存预热不得偷偷
创建 EGLContext 或连接窗口。身份在无 Context 准备阶段的来源需先写清契约。
以有限会话缓存开始，当前欠压条件下不新增生产磁盘耐久性实验。

**用户已确认暂缓 C1，保留原始实验与分析，不接入生产。** GLSL 配对 Preview 约
4.78ms、Master 约 10.71ms 的收益，相对完整启动约 2%/3%，且首次 miss 增加成本；
目前不足以优先承担缓存维护成本。约 8.5ms 安装构造重叠也下调优先级。
下一轮转向实际交互与连续动画的逐帧成本：先测量和归因，提出确定方案，经用户确认
后再实现。辅助 shader 定位与缓存生产化留待明确需求，不依据初始化假设改驱动。

### 13.6 证据与补记

根目录：`/home/ss/build/prism/validation/shader-cache-c4d0f96d3da23701-20261012T050748Z/`。
`REPORT.md`、`cache-analysis.json/md`、`diagnostic-build.json`、`cache-boundary-proof.json`
及 `diagnostic-tests/` 绑定实际包装/构建/计时。`captured-sha256.json` 校验 472 个回读
文件，包括全部原生 JSON/events/log 与 Prism blob；79 个实际分析输入另有 SHA256。

首次直接回读因冗余 Mesa 副本超过旧 64MiB 导出界限被拒，失败日志保留。只调整
仓库外采集选择，排除约 65.2MB 的重复 Mesa 文件后成功；seed 前后 inventory 仍保留。
没有因此重跑目标、修改计时或删除缓存。整轮载荷校验仍实际通过。

正式服务、Pi 原项目/构建缓存/会话及 Windows 备份未改。文档补记另存非 Markdown
输入不变证明；这不是新全量生产构建、实体屏视觉、动画 FPS 或全历史回归验收。
