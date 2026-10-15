# WSL 构建与验证产物清理

## 执行时机与范围

每进入一个新的开发步骤前，先检查 WSL 的产物占用和正在运行的构建/验证，再清理
已过时的展开副本。用户已授权此例行维护，不需要每轮重新确认。清理范围为
`/home/ss/build/prism`，开发工具为仓库的 `tools/cleanup-wsl.py`。

清理不是重新编译或重跑目标测试的理由；本机清理检查不能作为 Pi 原生/GPU 验收。
仍在运行或即将使用的交叉构建、验证输入不能清理。WSL 构建与 Pi 测试并行时，
已冻结且被目标使用的产物同样属于当前输入。

## 保留与回收规则

| 内容 | 规则 |
| --- | --- |
| 当前 `dev`/`prod` 构建 | 完整保留；不要删除 manifest 列出的测试 ELF 来“瘦身” |
| GCC14、sysroot、清洁 Skia SDK、工具 | 保留；旧 SDK 与包修复原件涉及 SIGILL/损伤来源，也保留 |
| 源码、源码测试、Git、设计封存 | 保留，包括 `docs/archive/`；测试源码与测试运行副本是不同内容 |
| 最新完整验证与正在使用的冻结输入 | 整轮保留；不得以压缩包存在为由清掉当前部署输入 |
| 历史报告、日志、manifest、trace、captured、失败证据 | 保留；清理不抹去未闭合问题，也不改变历史结果 |
| 旧 bundle `root`、旧验证 `stage` | 只有全部内容与保留归档逐文件校验一致才清展开副本 |
| 历史诊断 `build`、`baseline-frozen`、旧安装暂存 | 唯一二进制及调试信息先压缩归档、完整验证，再清展开树 |
| 无完整归档覆盖或内容不一致的目录 | 保留并记录跳过原因，不按名称猜测可重建性 |

不执行 `git clean`、全局缓存清空、软件包卸载或 `rm -rf build/*`。不接触 Pi 原项目、
Pi 会话、Pi 构建缓存、Windows 备份。禁止沿符号链接越过范围或删除活动进程使用的目录。

## 每轮流程

1. 查看 `du`/`df` 和当前进程；读取当前构建 manifest，确定本轮冻结输入及最新证据。
2. 列出候选绝对路径、占用和保留归档。开发工具默认只预览；执行时使用 `--apply`。
3. 对重复展开树核对归档 member 路径、类型、文件尺寸、权限与 SHA256；对唯一旧产物
   先建立新压缩归档并验证。任一失败均不删除源树。旧 file-only 归档未收录的空目录，
   在恢复标记中单独保存完整目录元数据；不豁免任何文件内容校验。
4. 在原目录旁保留恢复标记与执行 JSON。归档仍在原 WSL 产物目录，恢复后才能重跑
   引用旧展开路径的历史诊断脚本，不能把已清理的展开目录当作可直接运行的 payload。
5. 记录前后占用、实际回收、跳过原因；核对当前构建 manifest/CMakeCache 未变化。

清理工具属于开发维护，不安装进生产包。它采用有限目录白名单；新增目录模式先审查
归属和保留要求，再扩展规则，不以命令参数放开任意删除路径。当前保留名单需要在新一轮
证据冻结后更新；默认保留项没有过期时间。当前额外保留路径记录在
`/home/ss/build/prism/cleanup-protected.json`；新冻结输入应在清理前加入保留名单。

```sh
# 预览一份旧展开副本；prefix 以实际归档结构为准。
python3 tools/cleanup-wsl.py prune /home/ss/build/prism/validation/OLD-RUN/stage \
  --archive /home/ss/build/prism/validation/OLD-RUN/payload.tar.gz
# 唯一旧诊断构建先归档；去掉 --apply 可预览。
sudo -n python3 tools/cleanup-wsl.py archive /home/ss/build/prism/validation/OLD-TOOLING/build --apply
```

执行时需要能检查相关进程的 cwd、打开文件和映射；无法检查则停止，不能把权限不足
解释为没有进程使用。必要时使用本机 `sudo -n` 完成检查和清理，归档/记录仍归原用户。

## 恢复历史产物

以清理时留下的 JSON 为准，先核对归档 SHA256，再在空暂存目录查看和恢复内容：

```sh
sha256sum /absolute/path/to/retained.tar.gz
tar -tzf /absolute/path/to/retained.tar.gz
mkdir /absolute/path/to/empty-restore-directory
tar -xzf /absolute/path/to/retained.tar.gz -C /absolute/path/to/empty-restore-directory
```

不同旧归档的 member 前缀可能不同；恢复标记记录所用前缀及原路径。恢复冻结 ELF 只
用于对应的历史分析，后续生产开发继续使用当前交叉构建和当前契约。

精确恢复时依次执行标记里的 `prepare_restore`、`prepare_directories`、`restore_command`
和 `finalize_restore` 命令数组；后两组目录处理负责恢复空目录、归属与权限。
先检查目标路径为空，避免覆盖正在使用的新文件。含 `./` 的非规范 prefix 组合会拒绝清理，
源树保留。标记中的 GNU tar 命令保持与校验一致的连续 tar 读取语义。

## WSL 与 Windows 空间

`du` 与 `df` 记录的是 WSL Linux 文件系统中的占用/可用空间。删除文件后，Windows 上
动态 VHDX 的实际文件大小未必立即缩小；离线压缩 VHDX 需要独立处理，本流程不执行。

## 2026-10-14 首次清理

清理前 `/home/ss/build/prism` 实际分配 **69,947,052,032 字节**。完整保护当前 `dev`
265 ELF、构建记录、SDK，以及以下最新证据目录：

- `validation/wm-surface-units-5047651c496b-20261014T055652Z`
- `validation/wm-surface-native-5047651c496b-20261014T055900Z`
- `validation/wm-surface-summary-20261014`

详细清单、校验与回收记录放在 `/home/ss/build/prism/cleanup-20261014/`。
旧 `frame-cost-97c9b688d7a8ea11-20261012T055614Z/stage` 没有旁置归档，保留。
旧 physical `install-stage` 与其旁置 snapshot 不完全相同，不能按重复副本直接删除。
本轮已将三份 physical 安装树分别完整归档验证，再回收展开内容。

结果：七份旧 bundle 展开树、164 份旧验证 stage 已清理；22 份历史诊断构建及四份
安装暂存先归档后清理。最终占用约 **36.9 GiB**，净释放约 **28.2 GiB**。原始日志、
捕获、追踪、源码快照和压缩 payload 保留；当前构建记录/CMakeCache 哈希不变，
265 个 ELF 全部仍在，三个最新 WM 证据目录完整保留。未联系 Pi。

开发清理工具的独立临时目录测试 **15/15** 通过，包含实际 GNU tar 恢复、权限、空目录、
连续 tar、错误哈希、保护路径、链接和进程占用边界。代码风格与 diff 检查通过。
