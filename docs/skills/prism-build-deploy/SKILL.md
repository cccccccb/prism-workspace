---
name: prism-build-deploy
description: Build Prism for WSL x86_64 and ARM64 (Raspberry Pi 4B), launch the headless WSL desktop with WayVNC remote preview, run authorized WSL artifact cleanup, and enforce Pi hardware/power safety boundaries. Use for compiling, packaging, remote preview, deployment, or build troubleshooting.
---

# Prism 编译、远程 VNC 预览与部署手册（`prism-build-deploy`）

> 面向**刚接手 Prism 构建/调试环境的小白与 AI**。本文只给**精确目录、可复制命令、保护红线和成功判据**，不讲底层工具链原理。

---

## 🚨 STOP：运行任何编译、清理或部署命令前强制检查（禁止跳过）

1. **先分清两套构建目录，绝对不许混用**：
   - **WSL 本机 x86_64（跑 CTest、本机 `prismc`、无头 WayVNC 预览）**：
     - 构建目录：`/home/ss/build/prism/wsl-x86_64`
     - 安装目录：`/home/ss/build/prism/wsl-x86_64-prefix`
     - Skia 目录：`/home/ss/build/prism/wsl-x86_64-skia`
   - **树莓派 4B ARM64 交叉编译（目标板产物）**：
     - 构建目录：`/home/ss/build/prism/dev`
     - 工具链：`/home/ss/opt/prism-wsl-tooling/arm64-toolchain.cmake`
     - Skia 目录：`/home/ss/opt/prism-skia-arm64-clean`
2. **铁律：严禁破坏永久保护目录**：
   绝不删除、覆写或 `rm -rf`：`/home/ss/opt/prism-arm64-sysroot`、`/home/ss/opt/prism-skia-arm64*`、`/home/ss/opt/prism-wsl-tooling`、`/home/ss/build/prism/wsl-x86_64-skia`、仓库 `tests/`、Windows 备份、Pi 正式桌面与历史日志/证据！
3. **树莓派安全门禁**：未收到用户明确指令、或 Pi 存在未消除的供电告警（`under_voltage`）时，**禁止**向 Pi 下发目标回归测试或替换 Pi 正式桌面！

---

## ❌ 高危“自作聪明”黑名单（踩中会毁环境或白忙活）

| ❌ 绝对禁止（自作聪明 / 危险操作） | ✅ 唯一正确做法 |
| :--- | :--- |
| 在仓库根目录直接建 `build/` 编译污染 git 工作区 | 始终在仓库外的 `/home/ss/build/prism/...` 构建 |
| 交叉编译 ARM64 时漏传 `-DPRISM_HOST_PRISMC=...` | 交叉编译必须指向宿主机 x86_64 的 `prismc`（如 `/home/ss/build/prism/wsl-x86_64-prefix/bin/prismc`） |
| 在 WSL 直接运行 `/home/ss/build/prism/dev/bin/...` 的 ARM64 ELF | WSL 本机运行与 E2E 一律使用 `/home/ss/build/prism/wsl-x86_64-prefix/bin/...` |
| 用 `rm -rf /home/ss/build/prism/*` 或 `git clean -fdx` “清空间” | 只能使用仓库工具 `python3 tools/cleanup-wsl.py`（先不加 `--apply` 预览，核验归档后再 `--apply`） |
| 拉起 WSL 桌面时单独手启 `prism-wm` 和 `prism-launcher` 却不配对 fd | 必须由 **`prism-session-runtime`** 统一拉起（它负责自动打通 `prism-wm` 与 `prism-launcher` 内部控制套接字） |
| 在 WSL 无头桌面直接启用硬件 DRM 后端 | WSL 无头必须设置 `WLR_BACKENDS=headless`、`WLR_LIBINPUT_NO_DEVICES=1`、`WLR_RENDERER=pixman`、`LIBGL_ALWAYS_SOFTWARE=1` |
| 未经用户允许就在 Pi 跑全量测试，或用 WSL 软渲染结果冒充 Pi GPU 验收 | 明确标注验证环境是“WSL x86_64 软件渲染”，绝不替代 Pi 实机/GPU 结论 |

---

## 4 个高频任务快速入口（完整命令见手册）

1. **改完代码做双架构编译校验**：
   - 先编 WSL x86_64 + 安装 + 跑现有 CTest（不私自增删用例）。
   - 再编 ARM64 目标验证交叉编译 0 错。
   - 精确命令见 [编译与 WSL WayVNC 实操手册](references/build-and-vnc-runbook.md) 第 1–2 节。
2. **在 WSL 拉起整套桌面并通过 Windows VNC 预览**：
   - 依次启动 `prismd` → `prism-session-runtime` → `wayvnc 0.0.0.0 5900`。
   - 精确环境变量、启动顺序与排错见 [编译与 WSL WayVNC 实操手册](references/build-and-vnc-runbook.md) 第 3 节。
3. **开发步前例行清理 WSL 过时展开产物**：
   - 按 [WSL 产物清理与 Pi 安全手册](references/cleanup-and-pi-safety.md) 先查 `du`/`df` 与进程，再用 `tools/cleanup-wsl.py` 预览并执行。
4. **树莓派 4B 部署与调试**：
   - 必须先核对供电状态与保护边界，按 [WSL 产物清理与 Pi 安全手册](references/cleanup-and-pi-safety.md) 第 2 节执行。

---

## 必须按需查阅的详细手册

- **WSL x86_64 / ARM64 精确构建命令 + WayVNC 远程桌面拉起脚本**：[references/build-and-vnc-runbook.md](references/build-and-vnc-runbook.md)
- **WSL 产物安全清理命令 + 树莓派 4B 供电与部署边界**：[references/cleanup-and-pi-safety.md](references/cleanup-and-pi-safety.md)

---

## 🏁 交付退出门禁（未全部确认严禁回复“已完成”）

- [ ] 改动的 C/C++ 目标已在 WSL x86_64 与 ARM64 均完成编译（0 错误），且现有 CTest 全通过。
- [ ] 所有构建与临时目录均位于仓库外，未触碰任何保护目录，未污染 `git status`。
- [ ] 如启动了后台预览服务（`prismd`/`prism-session-runtime`/`wayvnc`），需明确告知用户端口号、PID 及停止方式；纯验证脚本跑完必须清理临时进程和 `/tmp` 目录。
- [ ] 汇报中明确区分“WSL 验证结果”与“树莓派实机待测项”，绝不混淆。
