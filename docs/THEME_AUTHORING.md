# 主题包编写指南

主题运行时责任与切换协议以 [DSL_THEME_RUNTIME.md](DSL_THEME_RUNTIME.md) 为准。本页说明当前单一作者契约。

## 包结构、发现顺序与继承

包入口为 `<themes_root>/<id>/theme.prism#Default`：显式 `import Prism.Theme as D`，在 `export document Default` 内声明：

- **独立根主题**：`D.Theme("<id>", name: "显示名称", motion: "prism", iconTheme: "prism-default") { ... }`
- **派生继承主题**：`D.Theme("<id>", name: "显示名称", extends: "glass") { ... }`（只需覆写差异 Token、色板或材质；`motion`、`iconTheme`、全部基础 Token/色板/材质/装饰均自动继承自父主题，最大继承深度 8，自动检测循环依赖）。

运行时按 **XDG 分层发现顺序**查找主题与继承父包：
1. `$XDG_DATA_HOME/prism/themes`（未设置时回退到 `$HOME/.local/share/prism/themes`）
2. 系统/部署目录（`--themes-root` 或运行前缀下的 `share/prism/themes`）

同名主题按上述优先级覆盖；子主题可跨层继承系统内置的 `glass`。不写作者 `schemaVersion`；输出快照协议编号保持 `5`。ID、Token、色板与材质名长度 `1..64`（色板名匹配 `^[a-z0-9][a-z0-9_-]*$`）；解析后总预算为 **2048 个 Token**、**64 个材质**、编码 Payload 上限 **262144 字节**（源码单包闭包仍为 65536 字节）。

现成完整基准为 `resources/themes/glass/theme.prism`，其余内置主题均通过 `extends: "glass"` 稀疏派生：

| ID | 继承关系 | 窗口/面板背景 | 模糊 | 圆角 |
| --- | --- | --- | --- | --- |
| `glass` | 基准根主题 | 半透明 tint | 开启 | 开启 |
| `translucent` | `extends: "glass"` | 半透明 tint | 关闭 | 开启 |
| `transparent` | `extends: "glass"` | 全透明 | 关闭 | 开启 |
| `square` | `extends: "glass"` | 不透明 | 关闭 | 关闭 |

四包保持相同 Shell 保留带与 BSP 间距；当前热切换仍拒绝改变 Shell/BSP 布局指标（`shell_top_height`、`shell_bottom_height`、`dock_width`、`outer_gap`、`inner_gap`）的候选包。

## 开放色板（Open Palettes）与明暗/对比度元数据

主题 ID 决定材质与圆角风格；`colorScheme` 独立选择任意已声明色板（如 `dark`、`light`、`high-contrast-dark`、`nord-dark` 等），不创建 `glass-light` 等重复包。切换主题保留当前色板，切换色板保留当前主题。

顶层 Token 构成默认 `dark` 基础色板；通过 `D.Palette("<id>", polarity: "dark"|"light", contrast: "normal"|"high")` 声明命名色板：

```prism
import Prism.Theme as D;
export document Default {
    D.Theme("my_theme", name: "My Theme", extends: "glass") {
        D.String("font_ui", value: "Inter")
        D.Color("accent", value: #FF79C6FF)

        D.Palette("high-contrast-dark", polarity: "dark", contrast: "high") {
            D.Number("blur_radius", value: 0)
            D.Color("text", value: #FFFFFFFF)
            D.Material("panel", blur: 0, borderWidth: 2)
        }
    }
}
```

- `D.Palette` 内支持覆写 `D.Number`、`D.Color`、`D.String`、`D.Gradient`（须与基类同名同类型）以及已有材质的部分字段覆写（如 `D.Material("panel", blur: 0, borderWidth: 2)`，不可在色板内新增材质或声明 `extends`）。
- 编译器在准备与列表扫描阶段会校验**所有**色板的 Token 与材质覆写，不因未选中而掩盖错误。
- `glass` 内置 `dark`（隐式基础）、`light`（`polarity: "light", contrast: "normal"`）和 `high-contrast-dark`（`polarity: "dark", contrast: "high"`），所有继承自 `glass` 的主题自动具备这三套色板。

## 声明原语与语义收敛

已移除固定的 `D.Layout` 与 `D.Controls` 特殊块，全部布局与控件参数已收敛为标准语义 Token：

- `D.Number("font_body", value: 14)`、`D.Color("text", value: #F4F7FCFF)`、`D.String("font_ui", value: "sans")`、`D.Gradient("auroraSpectrum", value: "linear(...)")` 定义有类型 Token。颜色为 `#RRGGBB` 或 `#RRGGBBAA`。
- Token 支持同类型 `"@other_token"` 前向引用，循环、未知引用与类型不匹配会被拒绝。
- **内置字体 Token**：`@font_ui`、`@font_mono`、`@font_serif`，可直接绑定到 Lumen 的 `fontFamily: @font_ui` 并随主题热切换刷新。
- **Shell/BSP 布局与控件核心 Token**：`shell_top_height`、`shell_bottom_height`、`dock_width`、`outer_gap`、`inner_gap`、`hover`、`focus`、`toggleKnob`、`control_focus_width`、`toggle_inset`、`toggle_knob_radius`、`toggle_track_radius`、`inner_shadow_y`。
- **通用语义辅助色板**：系统主题不保留应用私有 Token，仅提供通用语义辅助强调色 `@accent`、`@paletteRose`、`@paletteCyan`、`@paletteAmber`。
- `D.Material("<name>", ...)`: 必须提供 `"window"`、`"panel"`、`"card"`、`"control"` 四种核心材质；扩展材质支持 `extends: "<base_material>"` 稀疏继承（例如 `D.Material("dockTile", extends: "control", tint: "@dockTileTint", border: "@dockTileBorder")`），继承深度上限 8 且拒绝循环。
- `D.Decoration("normal"|"focused"|"fullscreen", ...)`: 三态必填，`shape` 固定为 `"window"`。

## 发现、切换与控制面

开发或运行期可通过 CLI 或 `prism-mcp` 发现并切换主题与开放色板：

```sh
# 列出 XDG 用户层与系统层所有可用主题、继承关系及色板元数据
prism-msg list_themes

# 运行期切换主题与任意命名色板
XDG_RUNTIME_DIR=/run/user/1000 prism-msg set_theme square
XDG_RUNTIME_DIR=/run/user/1000 prism-msg set_color_scheme high-contrast-dark
XDG_RUNTIME_DIR=/run/user/1000 prism-msg get_theme
```

在 `prism-mcp` 中，可通过 `prism_window_control(op="list_themes")` 或 `prism_get_overview().result.theme.available_themes` 获取完整可用主题与色板列表，并通过 `prism_window_control(op="set_theme" | "set_color_scheme", value=...)` 实时切换。
