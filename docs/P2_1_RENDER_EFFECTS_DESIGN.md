# P2-1 渲染特效、GLES Shader、阴影模型与图标子系统重构设计

> 状态：已定稿（2026-12-24）
> 范围：渲染数据契约层（渐变结构化 IR + 动态多层阴影）、合成器 GPU 渲染层（外置 GLSL + 共享 `wm::gl` + Dual-Kawase 金字塔毛玻璃）、客户端图标子系统（DPI 物理像素缩放 + 原生矢量 SVG `IIconCodec` + 动态多桶 PNG + 有界 LRU 缓存）。
> 契约策略：遵循 `docs/RELEASE_POLICY.md` 首次发布前单一契约原则，保持现有 `kPirFormatVersion = 1` 与 `ThemeSnapshot::schema_version = 5`，同步迁移所有生产方、消费方与资源文件，不留双轨兼容层。

---

## 一、设计目标与分层边界

| 痛点 | 旧实现缺陷 | P2-1 目标架构 | 归属层 |
| :--- | :--- | :--- | :--- |
| **渐变字符串二次解析** | 编译期 `ParseGradientSpec` 校验后丢弃结果，经 `PRISM_LUMEN_GRADIENT_PREFIX` 拼串传到 `runtime`，在节点创建、Patch、主题热切换中反复词法解析 | 编译期降级为结构化 `GradientTemplate` 常量表（`.pir` 二进制编码），`RuntimeValue` 传递 4 字节 `GradientId`，运行时 O(stops) 查表填色，`ParseGradientSpec` 彻底退出运行时热路径 | `prism/contracts` + `prism/ir` + `prism/lumen` + `prism/runtime` |
| **固定 3 槽阴影** | `ThemeMaterial` 与 `Style` 拍平 15 个离散字段，`render_tree.cpp` 硬编码 `ambient` / `key` / `inner` 3 分支，80% 无阴影节点背负内存与 diff 开销，无法叠加 4+ 层光学阴影 | 统一 `contracts::ShadowSpec` 与动态列表 `std::vector<ShadowSpec> shadows`；主题 DSL 新增 `D.Shadow(...)` 子项支持任意层数；保留组件标量 `shadow*` 快捷属性映射至主外阴影层以无缝兼容动效 | `prism/contracts` + `prism/theme` + `prism/runtime` |
| **Shader 内嵌 C++ + 2-pass 5-tap 模糊** | GLSL 源码硬编码在 `.hpp/.cpp`，两处重复 EGL/Program 样板；固定半分辨率 H+V 5-tap 高斯在 `r>=16..32px` 出现 Nyquist 欠采样重影且大核带宽高 | GLSL 外置至 `prism/src/wm/shaders/*.{vert,frag}` 并安装到 `/usr/share/prism/shaders/`（支持 `PRISM_SHADER_DIR` 覆盖 + 构建期 `glslangValidator` 校验）；抽取共享 `wm::gl::ShaderProgram`；升级为 **Dual-Kawase 金字塔模糊** 并更新局部损伤规划 | `prism/src/wm` + `cmake` |
| **仅 24/48 PNG 图标桶** | 硬编码 `>24 ? 48 : 24`；未乘 `SkCanvas` 设备缩放比导致 HiDPI 发糊；无矢量运行时 Codec；`cache_` 无界增长 | `ReplayIcon` 从 `SkCanvas::getTotalMatrix()` 提取有效缩放比计算 `physical_px`；通过 `IIconCodec` 接入纯 C++ MIT `lunasvg` 原生矢量 SVG 光栅化（含 4 通道 symbolic 语义色支持）；PNG 路径动态读取 `index.theme` 全部桶；引入有界字节预算 LRU 缓存 | `prism/render_skia` + `third_party` |

---

## 二、阶段 1：渐变结构化 IR 与动态多层阴影

### 2.1 编译期结构化渐变 IR（消除运行期字符串解析）

#### 1. 共享契约类型（`prism/include/prism/contracts/gradient.hpp`）
- 新增 `GradientStopTemplate` 与 `GradientTemplate`：
  ```cpp
  struct GradientStopTemplate {
      double offset{0.0};
      Color literal_color{0, 0, 0, 255};
      std::string theme_token; // 空串表示纯字面量颜色；非空表示运行时查 @theme_token
      bool operator==(const GradientStopTemplate &) const = default;
  };

  struct GradientTemplate {
      GradientKind kind{GradientKind::Linear};
      double angle_deg{90.0};
      std::vector<GradientStopTemplate> stops;
      bool uses_theme_token{false};
      bool operator==(const GradientTemplate &) const = default;
  };
  ```
- 新增编译期解析函数与运行时求值函数：
  - `std::optional<GradientTemplate> ParseGradientTemplate(std::string_view text)`：仅在编译期（`prism/lumen`、`prism/theme`）调用，一次性完成词法分析、角度与百分比归一化、缺省 offset 线性插值以及合法性校验。
  - `std::optional<Gradient> ResolveGradientTemplate(const GradientTemplate &tmpl, const GradientColorResolver &resolver)`：运行时 O(stops) 线性扫描（2~8 个 stop），纯字面量直接拷贝 RGBA，仅对 `theme_token` 非空的 stop 调一次主题色查表，零词法解析、零浮点解析、零字符串分配。
  - `ParseGradientSpec` 保留给主题编译与静态前端（内部直接复用 `ParseGradientTemplate` + `ResolveGradientTemplate`），**`prism/runtime/` 中零调用**。

#### 2. Lumen 二进制 IR 与运行时传递
- `prism/include/prism/ir/compiled_package_ir.hpp`：
  - 新增 `CompiledGradientStopDesc { double offset; std::uint32_t rgba; StringSlice theme_token; }` 与 `CompiledGradientDesc { std::uint8_t kind; bool uses_theme_token; double angle_deg; IndexRange stops; }`；
  - `CompiledPackageIR` 增加 `std::vector<CompiledGradientStopDesc> gradient_stops;` 与 `std::vector<CompiledGradientDesc> gradients;`；
  - `ScalarValue(ValueKind::Gradient)` 与 `ExprOp(ExprOpCode::PushGradient)` 的 `u32_a` / `arg_a` 直接存 `gradient_id`（`u32_b` / `arg_b = 0`）；
  - `pir_codec.cpp` 同步读写 `gradient_stops` 与 `gradients` 两个定长表。
- `prism/include/prism/lumen/runtime.hpp`：
  - **删除 `#define PRISM_LUMEN_GRADIENT_PREFIX`**；
  - 新增 4 字节值类型 `struct GradientId { std::uint32_t index{ir::kInvalidIndex}; };` 并纳入 `RuntimeValue` variant；
  - `OpPushGradient` 直接压栈 `GradientId{op.arg_a}`，零堆分配。
- `prism/include/prism/runtime/property.hpp` & `blueprint.hpp`：
  - `GradientSpecRef` 升级为结构化 `GradientTemplateRef { contracts::GradientTemplate gradient; DslProperty target; }`；
  - `scene_nodes.cpp`、`scene_node_patches.cpp` 仅调用 `contracts::ResolveGradientTemplate()`，彻底移除 `ParseGradientSpec`。

---

### 2.2 动态多层阴影模型（替代固定 3 槽）

#### 1. 统一值类型（`prism/include/prism/contracts/theme.hpp`）
- 定义统一阴影层结构 `contracts::ShadowSpec`：
  ```cpp
  struct ShadowSpec {
      double offset_x{0.0};
      double offset_y{0.0};
      double blur{0.0};
      double spread{0.0};
      Color color{0, 0, 0, 0};
      std::optional<Gradient> gradient;
      ShadowStyle style{ShadowStyle::Normal};
      bool inset{false};
      bool operator==(const ShadowSpec &) const = default;
  };
  ```
- `ThemeMaterial`：
  - 删除 `shadow_blur`、`shadow_y`、`shadow`、`shadow_spread`、`shadow_style`、`ambient_shadow_blur`、`ambient_shadow_y`、`ambient_shadow_spread`、`ambient_shadow`、`inner_shadow_blur`、`inner_shadow_y`、`inner_shadow` 等 12 个硬编码字段；
  - 统一替换为 `std::vector<ShadowSpec> shadows;`（有序列表：保持绘制序，验证范围 `blur ∈ [0, 128]`、`offset_x/y ∈ [-128, 128]`、`spread ∈ [-64, 64]`、最多 16 层防恶意膨胀）；
  - `prism/contracts/theme.cpp` 二进制编解码与校验同步迁移。

#### 2. Theme DSL 声明与继承语义
- 在 `prism/runtime/dsl_standard_theme.cpp` 中为 `D.Material` 新增子策略 `Strategy::ThemeShadow`（即 `D.Shadow(...)`）：
  ```prism
  D.Material("panel", tint: "@panelTint", radius: "@panel_radius", blur: "@blur_radius",
             borderWidth: 1, border: "@border", inputShape: "bounds") {
      D.Shadow(blur: "@panel_ambient_shadow_blur", y: "@panel_ambient_shadow_y",
               spread: "@panel_ambient_shadow_spread", color: "@ambientShadow", style: "outer")
      D.Shadow(blur: "@panel_shadow_blur", y: "@panel_shadow_y",
               color: "@shadow", style: "outer")
      D.Shadow(blur: "@panel_inner_shadow_blur", y: "@inner_shadow_y",
               color: "@innerShadow", inset: true)
  }
  ```
- 继承规则（`extends` 与 Palette material override）：
  - 若子 Material 显式声明了子 `D.Shadow(...)` 节点，则以子列表覆盖父级阴影栈（空 `clearShadows: true` 或显式 `D.Shadow(blur: 0, ...)` 可清零）；若子 Material 未声明任何 `D.Shadow`，则完整继承父级 `shadows`。
  - 同步迁移 `resources/themes/glass/theme.prism` 及其衍生主题（`square` / `translucent` / `transparent`）。

#### 3. Runtime `Style` 与组件级单属性动画衔接（决策 2A）
- `Style`（`prism/include/prism/runtime/scene.hpp`）：
  - 将 `ambient_shadow_*`、`inner_shadow_*` 全部收敛进 `std::vector<contracts::ShadowSpec> shadows;`（按需堆分配，80%+ 无阴影节点零额外开销）；
  - **主阴影槽位衔接（保证现有组件写法与 hover 动效零破坏）**：
    - `material` 应用时，把 `material->shadows` 完整拷入 `style.shadows`；
    - 节点显式书写标量 `shadowBlur` / `shadowX` / `shadowY` / `shadowSpread` / `shadowColor` / `shadowStyle` / `shadowGradient`（以及运行期动画插值 `shadowBlur`/`shadowY`/`shadowColor`）时，写入/覆盖主外阴影槽（若 `shadows` 中已有首个 `inset == false` 项则原位更新，否则追加）；
    - 节点显式书写 `innerShadowBlur` / `innerShadowY` / `innerShadowColor` 时，同理原位更新首个 `inset == true` 项（不存在则追加）；
    - 这样 `Scene` 属性绑定与动画系统继续以 O(1) 标量轨道工作，同时底层 `render_tree.cpp`、`popup_surface_prepare.cpp`、`scene_dialog_surface.cpp`、`scene_theme.cpp` 全部统一遍历 `style.shadows`：
      - `AppendShadowAndFillVisuals`：遍历所有 `!s.inset` 且可见的层发射 `ShadowVisual`；
      - `AppendBorderAndOverlayVisuals`：遍历所有 `s.inset` 且可见的层发射 `ShadowVisual`；
      - `popup_surface_prepare.cpp`：遍历所有 `!s.inset` 层求外扩包络最大值；
      - `scene_theme.cpp`：单行 `ls.shadows != ps.shadows` 完成全量 diff。

---

## 三、阶段 2：WM 外置 GLSL Shader 与 Dual-Kawase 金字塔模糊

### 3.1 外部 Shader 文件与共享 `wm::gl::ShaderProgram`
- 新增 `prism/src/wm/shaders/` 目录存放标准 GLES2 源码：
  - `fullscreen.vert`：通用全屏四边形顶点着色器（被 blur / material 复用）；
  - `kawase_down.frag`：Dual-Kawase 5-tap 降采样片元着色器；
  - `kawase_up.frag`：Dual-Kawase 8-tap 帐篷升采样片元着色器；
  - `surface_material.frag`：SDF 圆角/轮廓、玻璃着色、边框、阴影与极光边缘合成片元着色器；
  - `projection.vert` / `projection.frag`：窗口投影变换着色器。
- 抽取共享工具 `prism/src/wm/gl_shader_program.{hpp,cpp}`：
  - 统一 `GlContextScope`（EGL 保存/切换/恢复）、按搜索路径加载 `.vert`/`.frag`（优先级：`PRISM_SHADER_DIR` 环境变量 → `PRISM_INSTALL_SHADER_DIR`（`/usr/share/prism/shaders`）→ 编译期源码回退目录，用于本地开发自测）、编译/链接错误携带文件路径与 Shader InfoLog 精准上报。
  - CMake 安装规则：安装 `prism/src/wm/shaders/*` 至 `${CMAKE_INSTALL_DATADIR}/prism/shaders`；若构建机存在 `glslangValidator`，注册自定义构建检查目标校验所有 `.vert`/`.frag` 语法。

### 3.2 Dual-Kawase 金字塔毛玻璃模糊
- **层级映射策略**（根据逻辑 `blur_radius`，兼顾画质连续性与树莓派 4B VideoCore VI 带宽）：
  - `r <= 0`：跳过背景模糊；
  - `0 < r <= 6`：`levels = 1`（`1/2` 抓屏 → 1 级 down 到 `1/4` → 1 级 up 回 `1/2`），`offset = r / 6.0`；
  - `6 < r <= 18`：`levels = 2`（`1/2 → 1/4 → 1/8 → 1/4 → 1/2`），`offset` 随半径平滑插值；
  - `18 < r <= 36`：`levels = 3`（最深 `1/16`）；
  - `r > 36`：`levels = 4`（最深 `1/32`，上限 4 级防极小表面坍缩至 0×0，最小层级钳位 ≥ 2×2）。
- **FBO 金字塔链管理**：
  - `Paint` 结构将固定 `source` + `intermediate` 升级为 `std::array<BufferPtr, kMaxKawaseLevels + 1> mip_chain`（`mip_chain[0]` 为 `1/2` 抓屏与最终输出缓冲，`mip_chain[1..levels]` 按需惰性分配，切换 `levels` 或 resize 时按需复用/释放）。
- **局部损伤规划升级（`prism/src/wm/effect_dependencies.{hpp,cpp}`）**：
  - `MaterialDamage` 按 Dual-Kawase 有效支持半径（$\approx \text{offset} \cdot (2^{\text{levels}+1} - 1)$ + 滤波保护边）保守膨胀；
  - `RepaintPlan` 升级为 `capture` + `std::vector<PixelRegion> down_regions` + `std::vector<PixelRegion> up_regions` + `material`，按每一级金字塔的降采样倍率反向推导各级 scissor 区域；若损伤面积占比过大则优雅退回全量刷新。

---

## 四、阶段 3：DPI 感知多尺度 / 矢量 SVG 图标子系统与有界 LRU

### 4.1 物理像素请求与缩放感知
- `ReplayIcon(SkCanvas *canvas, const contracts::DrawIcon &icon)`：
  - 从 `canvas->getTotalMatrix()` 提取 X/Y 轴最大缩放因子 $s = \max(\|\mathbf{M} e_x\|, \|\mathbf{M} e_y\|)$（钳位至 `[0.5, 4.0]`）；
  - 计算物理目标像素 `raw_px = std::ceil(side * s)`；
  - 量化到平滑缓存阶梯（如精确整数像素步进至标准桶 `16, 20, 24, 32, 40, 48, 64, 96, 128, 192, 256`，防止连续缩放动画期间每一帧浮点抖动击穿缓存）；
  - `IconThemeLoader::Load` 签名升级接收 `int target_px`（物理像素），彻底移除 `SelectSizeBucket(logical_size > 24 ? 48 : 24)` 硬编码。

### 4.2 原生矢量 SVG `IIconCodec`（`lunasvg`）+ 动态 PNG 桶回退
- **矢量优先**：
  - 在 `third_party/lunasvg` 集成纯 C++ MIT 协议 `lunasvg`（无外部系统库依赖，CMake 静态编入 `prism_skia_raster`，天然支持 WSL x86_64 与 ARM64 交叉编译）；
  - 新增 `SvgIconCodec : IIconCodec`，实现 `DecodeAtSize(path, target_px)`：
    - 对 `-symbolic.svg` 注入与 `prism-icon-pack.py` 完全一致的 4 通道语义样式表（`.foreground/#000000`、`.error/#ff0000`、`.success/#00ff00`、`.accent/#0000ff`），直接渲染为 `IconPixelMode::SymbolicFourChannel` 的 `SkImage`，与现有 `MakeFourChannelSymbolicFilter(icon.palette)` 100% 复用（同一矢量只需按物理像素光栅化一次，切换暗/亮/高对比度主题配色无需重栅格化！）；
    - 对彩色 `.svg` 直接原色渲染为 `IconPixelMode::OriginalRgba`；
  - 主题检索顺序：先检查源矢量 `.svg`（`symbolic/`、`scalable/`、`actions/` 等），若找到则按 `target_px` 直接矢量光栅化；否则回退到预烘焙 PNG，并从 `index.theme` / `index.json` **动态解析可用尺寸列表**，选择最小的 `size >= target_px` 桶（若均小于则选最大可用桶），彻底取消 `24/48` 写死限制。

### 4.3 有界字节预算 LRU 缓存
- `IconThemeLoader` 缓存升级为双结构：
  - **正缓存（LRU）**：双向链表 + 哈希索引，按解码图像字节数 `width * height * 4` 记账，默认上限 **16 MB**（最多 512 项），超出时淘汰最久未用项；
  - **负缓存（Miss Cache）**：独立小型有界 LRU（上限 256 项），避免大量缺失图标污染正缓存；
  - 新增 `IconThemeLoader::ClearCache()` 供主题重载/内存紧张时主动回收。

---

## 五、分阶段验证与 OS 复核门禁

每个阶段完成编码后均执行：
1. `python3 tools/check-code-style.py --format && python3 tools/check-code-style.py`（800 行限制、`goto=0`、`clang-format-19`）；
2. OS 视角源码自审（分层边界、零冗余拷贝、无长 lambda、无内联协议字符串比较、所有权与资源释放）；
3. WSL x86_64 (`-j4`) + ARM64 (`-j4`) 双架构编译 0 警告 0 错误 + CTest 全绿；
4. 阶段 2 与阶段 3 部署至 `m@192.168.137.109` 实机验证并截屏对比画质（Dual-Kawase 毛玻璃、多层阴影、大尺寸/HiDPI 矢量图标锐度）。
