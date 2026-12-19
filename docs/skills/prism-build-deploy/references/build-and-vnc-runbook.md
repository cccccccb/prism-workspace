# WSL x86_64 / ARM64 编译与 WayVNC 远程桌面实操手册

> 配套技能：`prism-build-deploy`。以下均为可直接复制执行的精确命令，按步操作即可。

---

## 1. WSL 本机 x86_64 构建、安装与 CTest（日常最快闭环）

### 1.1 增量编译 + 安装 + 跑现有 CTest（构建目录已配置时）
```bash
cmake --build /home/ss/build/prism/wsl-x86_64 -j"$(nproc)"
cmake --install /home/ss/build/prism/wsl-x86_64 --prefix /home/ss/build/prism/wsl-x86_64-prefix
ctest --test-dir /home/ss/build/prism/wsl-x86_64 --output-on-failure
```
- 仅编单个目标（例如 `prism-mcp` 或 `prismc`）：
  ```bash
  cmake --build /home/ss/build/prism/wsl-x86_64 --target prism-mcp -j8
  ```
- **期望成功输出**：`100% tests passed, 0 tests failed out of 4`。

### 1.2 从零重新配置 WSL x86_64（仅当构建目录缺失时）
```bash
cmake -S /home/ss/project/prism-workspace -B /home/ss/build/prism/wsl-x86_64 \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DPRISM_BUILD_COMPOSITOR=ON \
  -DPRISM_ENABLE_GLES=ON \
  -DPRISM_SKIA_ROOT=/home/ss/build/prism/wsl-x86_64-skia \
  -DPRISM_SKIA_VARIANT=PrismGLES \
  -DBUILD_TESTING=ON
```

---

## 2. ARM64 交叉编译（树莓派 4B 目标）

### 2.1 增量编译（构建目录 `/home/ss/build/prism/dev` 已配置时）
```bash
# 全量编译
cmake --build /home/ss/build/prism/dev -j"$(nproc)"

# 或仅验证单个改动目标（例如 prism-mcp / prismd / prism-wm）
cmake --build /home/ss/build/prism/dev --target prism-mcp -j8
```

### 2.2 从零重新配置 ARM64（必须先保证宿主机已有可用的 x86_64 `prismc`）
```bash
cmake -S /home/ss/project/prism-workspace -B /home/ss/build/prism/dev \
  -DCMAKE_TOOLCHAIN_FILE=/home/ss/opt/prism-wsl-tooling/arm64-toolchain.cmake \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DPRISM_BUILD_COMPOSITOR=ON \
  -DPRISM_ENABLE_GLES=ON \
  -DPRISM_SKIA_ROOT=/home/ss/opt/prism-skia-arm64-clean \
  -DPRISM_SKIA_VARIANT=PrismGLES \
  -DPRISM_HOST_PRISMC=/home/ss/build/prism/wsl-x86_64-prefix/bin/prismc \
  -DBUILD_TESTING=ON
```
- 核对产物架构：`file /home/ss/build/prism/dev/bin/prism-mcp` 必须看到 **`ARM aarch64`**。

---

## 3. 在 WSL 中启动完整无头桌面 + WayVNC（供 Windows TigerVNC 连接）

### 3.1 准备隔离运行环境
```bash
export PREFIX=/home/ss/build/prism/wsl-x86_64-prefix
export XDG_RUNTIME_DIR=/tmp/prism-wsl-vnc
export XDG_DATA_HOME="$XDG_RUNTIME_DIR/data"
mkdir -p "$XDG_RUNTIME_DIR" "$XDG_DATA_HOME"
chmod 700 "$XDG_RUNTIME_DIR"

export WLR_BACKENDS=headless
export WLR_LIBINPUT_NO_DEVICES=1
export WLR_RENDERER=pixman
export LIBGL_ALWAYS_SOFTWARE=1
export PRISM_PREFIX="$PREFIX"
export PRISM_APP_DIR="$PREFIX/share/prism/apps"
```

### 3.2 按固定顺序启动 3 个组件（顺序不可颠倒）
1. **启动 `prismd`**：
   ```bash
   "$PREFIX/bin/prismd" >"$XDG_RUNTIME_DIR/prismd.log" 2>&1 &
   # 等待 $XDG_RUNTIME_DIR/prismd.sock 出现
   ```
2. **启动 `prism-session-runtime`**（自动拉起并配对 `prism-wm`、`prism-launcher` 与 Shell 应用）：
   ```bash
   export PRISM_SVC_SOCKET="$XDG_RUNTIME_DIR/prismd.sock"
   "$PREFIX/bin/prism-session-runtime" >"$XDG_RUNTIME_DIR/session.log" 2>&1 &
   # 等待 $XDG_RUNTIME_DIR/wayland-prism-0 与 $XDG_RUNTIME_DIR/prism-ipc.sock 出现
   ```
3. **启动 `wayvnc`**（监听 `5900` 端口供 Windows VNC 客户端连接 `127.0.0.1:5900`）：
   ```bash
   WAYLAND_DISPLAY=wayland-prism-0 wayvnc 0.0.0.0 5900 >"$XDG_RUNTIME_DIR/wayvnc.log" 2>&1 &
   ```

### 3.3 常见启动排错速查

| 现象 | 原因 | 立即处理 |
| :--- | :--- | :--- |
| `wayvnc` 报找不到 Wayland display | 未传 `WAYLAND_DISPLAY=wayland-prism-0` 或 `session-runtime` 尚未就绪 | `ls "$XDG_RUNTIME_DIR"` 确认存在 `wayland-prism-0` 后再启 `wayvnc` |
| 桌面黑屏或 Shell 应用没起来 | 未先 `cmake --install` 同步资源，或 `PRISM_APP_DIR` 未指向安装前缀 | 检查 `$PREFIX/share/prism/apps/` 下是否有 `prism_desktop`、`prism_topbar`、`prism_dock` 并看 `session.log` |
| `prism-mcp` 连不上 `prismd` / `prism-wm` | 环境变量未对齐当前会话目录 | 启动 `prism-mcp` 时显式传 `--svc-socket`、`--wm-socket`、`--launch-socket` |
| 端口 5900 被占用 | 上一次残留 `wayvnc` 进程未关闭 | `pkill -f wayvnc` 清理旧进程或改用其他端口（如 `5901`） |
