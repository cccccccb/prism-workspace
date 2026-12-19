# WSL 产物清理与树莓派 4B 实机安全边界

> 配套技能：`prism-build-deploy`。详细历史规则见 [docs/WSL_ARTIFACT_CLEANUP.md](../../../WSL_ARTIFACT_CLEANUP.md) 与 [docs/WSL_ARM64.md](../../../WSL_ARM64.md)。

---

## 1. WSL 例行产物清理（每步开发前可执行）

### 1.1 永久保护名单（绝对禁止删除或修改）
- 当前构建目录：`/home/ss/build/prism/dev`、`/home/ss/build/prism/wsl-x86_64`、`/home/ss/build/prism/wsl-x86_64-prefix`、`/home/ss/build/prism/wsl-x86_64-skia`
- 工具链与 SDK：`/home/ss/opt/prism-arm64-sysroot`、`/home/ss/opt/prism-skia-arm64*`、`/home/ss/opt/prism-wsl-tooling`
- 源码、测试与历史证据：仓库内一切源码与 `tests/`、最新验证目录、原始日志/trace/captured、`cleanup-protected.json` 中记录的路径
- 外部环境：Pi 本机文件/会话/缓存、Windows 备份、Git 历史

### 1.2 标准清理 3 步命令（先预览，再执行）
```bash
# 第 1 步：盘点空间与活动进程
df -h /home/ss/build/prism
du -sh /home/ss/build/prism/* 2>/dev/null | sort -h
cat /home/ss/build/prism/cleanup-protected.json 2>/dev/null || true

# 第 2 步：预览清理重复展开副本（无 --apply 不会删文件）
python3 tools/cleanup-wsl.py prune /home/ss/build/prism/validation/<OLD-RUN>/stage \
  --archive /home/ss/build/prism/validation/<OLD-RUN>/payload.tar.gz

# 第 3 步：确认归档校验一致且无进程占用后，加 --apply 执行
python3 tools/cleanup-wsl.py prune /home/ss/build/prism/validation/<OLD-RUN>/stage \
  --archive /home/ss/build/prism/validation/<OLD-RUN>/payload.tar.gz --apply
```
- 唯一历史诊断构建必须先归档并校验再清：
  ```bash
  python3 tools/cleanup-wsl.py archive /home/ss/build/prism/validation/<OLD-TOOLING>/build --apply
  ```
- 若工具报权限不足无法检查进程占用、或归档哈希不匹配：**立刻停止，保留目录**，严禁绕过工具手敲 `rm -rf`。

---

## 2. 树莓派 4B 实机操作安全红线

1. **供电检查优先**：
   - 运行任何 Pi 原生/GPU 测试前，先检查供电状态（`vcgencmd get_throttled` 或 `prism_system_info()` 的 `under_voltage_now` / `under_voltage_occurred`）。
   - **只要存在反复供电告警未解决，禁止运行目标回归测试！**
2. **禁止在 Pi 本机全量编译**：
   - 全部 ARM64 编译都在 WSL 用 GCC 14 交叉工具链完成；Pi 仅用于有边界的实机部署、原生测试与日志采集。
3. **禁止擅自替换 Pi 正式桌面**：
   - 调试/验收默认使用隔离暂存目录与受控会话，未经用户明确授权不得覆盖 `/usr` 下正式安装的桌面包或破坏 `tty1` 恢复。
4. **明确验收边界**：
   - 在 WSL 跑通的功能/MCP/VNC 验证只能标注为“WSL x86_64 软渲染验证通过”，不得宣称已闭合 Pi 实机 GPU 帧成本、SIGILL 或物理输入延迟项。
