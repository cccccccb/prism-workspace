# WSL2 ARM64 development and recovery

## 2026-10-10：D7c3 作者工具、Skill 与旧 AOT 清理

WSL GCC14 ARM64 构建 250 个 ELF，Pi 运行冻结副本期间并行复建成功且摘要一致。
专项 10/10，相关完整 82/82（79 个 CPU/SDK、3 个隔离 Wayland/V3D，场景 19/14/4）。
独立 starter ARM64 构建通过；新安装暂存 81 个生产文件，不含旧 AOT 工具和测试模板。
当前作者检查命令见 [DSL_AUTHOR_TOOLS](DSL_AUTHOR_TOOLS.md)，不在 WSL 执行目标 ELF。

整轮前后 251 文件、298,570,112 字节校验一致，单项只校验声明依赖；电源均为
0x50000/current_flags=0。独立 WM 已回收，证据回读、核验后清理私有 RAM 副本。
正式桌面、原 Pi 项目/缓存/会话和 Windows 备份未修改；这不是实体屏视觉或 FPS 验收。
报告：/home/ss/build/prism/validation/dsl-host-frontend-542f2dc5f5bf2595-20261010T103849Z/REPORT.md。
冻结指纹 542f2dc5f5bf25953f2462319ad2f02de54ceb16c7b249964f325d22651aaabf；
文档收尾后另存非 Markdown 输入不变证明，后续部署需重新构建绑定完整源码指纹。

## 2026-10-10：D7b1 来源、预算与两阶段发布任务

WSL GCC14 ARM64 全量构建完成，246 个 ELF；最终专项 Pi 测试与 WSL 全量构建并行，
随后同一完整构建的相关原生 **62/62** 通过。预算准入后创建来源、候选/index 持有统计、
排队后的来源复核、发布输出/安装输入保活、取消/超预算/失败保留和混合来源已验证。
生产 Host 包元数据、Slot 与 Preview/Master 调度的迁移仍待 D7b2。

整轮前后 **81 文件、150,768,082 字节**全量校验一致，单项只校验声明依赖。
最终逐项 0x50000/current_flags=0；早期专项暂存读数 0x50005，按既有用户供电例外
授权继续并保留记录，全局默认门禁未改。仅清理已结束且完整归档的 D7a 私有 RAM 副本。
正式桌面、Pi 原项目/缓存、会话及 Windows 备份未修改。

报告：/home/ss/build/prism/validation/dsl-frontend-task-fdcb63f90afa9140-20261010T031759Z/REPORT.md。
冻结指纹 fdcb63f90afa9140d238a00e2245a79ce6090ddffd8cdd79fd79687c987cd9f3；
补记后 1153 个非 Markdown 输入逐项不变，后续部署需重建绑定完整源码指纹。
编译工作空间为显式准入估计，待后续实测校准；本轮不是 Host 切换、Wayland/GPU、视觉或 FPS 验收。

## 2026-10-10：D7a 统一前端编译候选

D6c 已提交为 `ba0830f`。D7a 在 WSL 全量 GCC14 ARM64 构建完成，记录 245 个 ELF；
专项 Pi 测试与全量构建并行，最终相关原生 **59/59** 通过。四类候选、Preview 独立闭包、
来源释放、内容锁、限额/取消与发布前来源变化已验证；Pi 实际实现摘要与 WSL 生成的
源码/构建设置清单一致。Host/包元数据与调度预算在 D7b 迁移。

整轮前后 **78 文件、147,161,370 字节**全量校验一致，单项只校验声明依赖。
逐项健康读数 0x50000/current_flags=0，保留用户供电例外授权及全局默认门禁。
仅清理已结束且完整归档的 D6c RAM 副本；正式桌面、Pi 原项目/缓存、会话和备份未改动。

报告：/home/ss/build/prism/validation/dsl-frontend-bfb94c98c3a959fe-20261010T011533Z/REPORT.md。
冻结指纹 bfb94c98c3a959fea5e801260da661de318bfc748f41a349bf21ddf419d76eae，
补记后 1146 个非 Markdown 输入逐项一致；后续部署须重建绑定完整源码指纹。
本轮为 CPU 编译/资源链验证，不代表生产入口切换、Wayland/GPU、视觉或动画 FPS 验收。

## 2026-10-10：D6c 只读资源包、内嵌来源与工具

D6a/b 已提交为 `bd4dbf6`；D6c 在 WSL GCC14 ARM64 全量交叉构建完成，
记录 244 个 ARM64 ELF。专项 Pi 测试与全量构建并行，最终使用同一完整构建执行
相关原生 **58/58** 通过。只读文件/内嵌来源、包内模块和图片导入、短 authority、
内容锁/来源释放、索引与 payload 损坏/越界/声明/限额/取消、文件变化及打包工具
已验证。本轮未打开 Wayland/render worker/GPU，不是视觉或动画 FPS 验收。

整轮前后 **77 文件、144,735,242 字节**全量校验一致，单项只校验声明依赖。
逐项健康读数 0x50000/current_flags=0，显式记录用户供电例外授权，保留默认门禁。
仅清理此前已结束且完整归档的 D6b 私有 RAM 副本；正式桌面、Pi 原项目/缓存、
会话与 Windows 备份未替换或删除。

报告：/home/ss/build/prism/validation/dsl-resource-pack-a890c9fdf0abbb05-20261010T000921Z/REPORT.md。
冻结指纹 a890c9fdf0abbb0500dbbedb96ecf83e31abf820749a3aef25cec392e40df1e1；
补记后 1140 个非 Markdown 输入逐项一致。后续部署需重建绑定完整源码指纹。
资源包格式/工具见 [DSL_RESOURCE_PACK](DSL_RESOURCE_PACK.md)，D7 正式入口统一待实现。

## 2026-10-10：D6b 类型化资源与图片 owner

WSL 全量交叉构建完成，242 个 ARM64 ELF；专项 Pi 测试与全量构建并行，
最终相关原生 **57/57** 通过。资源常量/组件参数、Prepared/组合身份、实际数据锁、
异步内存 PNG 解码和 SDK preload/staged install/失败保留/释放已验证。
本轮没有打开 Wayland/render worker/GPU，不是视觉或动画 FPS 通过。

75 个部署文件、141,778,674 字节在整轮前后全量校验一致，单项只校验声明依赖。
逐项读数 0x50000/current_flags=0，记录用户当前供电例外授权；早期暂存 0x50005
记录保留。仅清理本轮已结束且已归档 WSL 的旧 RAM 副本以释放验证空间。
正式桌面、原项目/缓存、会话和 Windows 备份未替换或删除。

报告：/home/ss/build/prism/validation/dsl-resource-binding-79c11b0cbcd0146b-20261009T161323Z/REPORT.md。
冻结指纹 79c11b0cbcd0146b716809b4f57b43ad9523ba17c3072ff03e7dcf8d194c9fa7；
补记后 1129 个非 Markdown 输入逐项一致。后续部署需重新构建绑定源码指纹。
D6c 资源包、内嵌来源与工具，以及 D7 正式入口迁移仍待实现。

## 2026-10-09：D6a 二进制来源与资源路由

D1–D5b 已提交为 `8f7d8d2`；其后的 D6a 改动在 WSL 全量交叉构建完成（240 ARM64 ELF），
新增 Pi 原生测试与 WSL 全量构建并行，随后相关原生 **53/53** 通过。
来源实例/内容隔离、二进制限额、mount 与相对路径、`res://` DSL 导入及锁校验已覆盖；
typed data import、图片 owner 与资源包仍待 D6b/c，不代表 GPU/视觉/动画 FPS 通过。

私有 RAM 部署的 71 文件、123,067,258 字节整轮前后全量校验一致，单项只检查声明依赖。
显式记录用户当前供电例外授权，暂存/逐项读数 0x50000，逐项 current_flags=[0]；全局默认
门禁保持。早期新增夹具未限定 String 导致语义绑定失败的原始轮已保留，修正夹具后通过。
正式桌面、Pi 原项目/构建缓存和 Windows 备份未替换或删除。

报告：`/home/ss/build/prism/validation/dsl-resource-f04fc7e02f06030f-20261009T133447Z/REPORT.md`。
冻结指纹 `f04fc7e02f06030f8e445361fdc176c1c072d72875d26dab6a0c9af6633a9f08`；验证后
仅补记 Markdown，1122 个非 Markdown 输入逐项一致。后续部署须重新绑定完整构建指纹。

This project was recovered on 2026-10-08 from Raspberry Pi storage with known byte corruption.
The verified GitHub master checkpoint is `6a6f1cee244aeda9280261120831726766541271`.
The local `codex/wsl-arm64` branch adds the WSL workflow and updates two stale test assertions
for `DslProperty::Last` from 57 to 59, matching the added tooltip properties.

## Environment

- Windows WSL2 distribution: `PrismDebian`, Debian 13 x86_64; Linux user `ss`.
- Source: `/home/ss/project/prism-workspace`; build: `/home/ss/build/prism/{dev,prod}`.
- Tooling: `/home/ss/opt/prism-wsl-tooling`; read its `README.md` before deployment.
- GCC 14 AArch64 cross compiler, baseline ARMv8-A / Cortex-A72. Never use `-march=native`.
- Target sysroot: `/home/ss/opt/prism-arm64-sysroot`, matching Pi Debian 13 ARM64.
- Primary Skia SDK: `/home/ss/opt/prism-skia-arm64-clean`, rebuilt in WSL from pinned official sources.
  The Pi-extracted bootstrap SDK remains preserved at `/home/ss/opt/prism-skia-arm64`.
- Pi: `ss@192.168.137.6`. WSL SSH uses a dedicated key and a Windows SSH transport bridge.

Build and source writes belong in the WSL Linux filesystem, not the Pi TF card or `/mnt/c`.
Host Wayland scanner runs on x86_64; compiled application/test binaries are ARM64 and must run on Pi.
Do not run CTest directly against ARM64 binaries on WSL or claim that emulation validates GPU behavior.

```sh
bash /home/ss/opt/prism-wsl-tooling/configure.sh dev
PRISM_BUILD_JOBS=4 bash /home/ss/opt/prism-wsl-tooling/build.sh dev
python3 tools/check-code-style.py
```

`dev` includes all test/probe targets; `prod` uses `BUILD_TESTING=OFF` in a separate build directory.
Use `configure.sh prod` and `build.sh prod` when preparing a production configuration.
Completed builds record the Git revision, source fingerprint, CMake cache and ELF hashes.
Commit source changes and rebuild before a commit-named deployment. Do not use a stale manifest.

## Concurrent WSL build and Pi validation

Run the two machines concurrently whenever the next work is independent: while Pi validates
deployed version N, develop and cross-build version N+1 in WSL. Do not wait for the entire Pi
round before starting the next WSL build.

- Finish and preserve N's standalone package, manifest and tooling snapshots before reusing its
  WSL build directory. Pi runs only that verified deployment, never a live WSL build directory.
- Bind every test result and visual review to its build commit, manifest and file hashes. Keep
  deployed binaries, resources and captured runner/probe scripts fixed throughout that round.
- Each WSL build still needs a stable source snapshot. If development must continue during a
  build, use a separate worktree and build directory; do not edit the running build's source.
- Package N+1 only after its build completes. Deploy and switch the Pi validation session after
  N's round closes and its final full verification and evidence archival finish. Visual review
  also finishes before replacing the version the user is reviewing.
- A failed round keeps its original package and evidence for diagnosis. Independent WSL work
  may continue, but a newer successful build cannot replace or erase that failure result.

Full checks remain at the start and end of each Pi round; per-case checks cover only the case's
declared dependencies. Parallel WSL compilation does not count as a Pi test or visual pass.

## Pi testing and debugging

The pre-migration baseline was **31/32**, with `theme_compiler_test` receiving **SIGILL**.
Native/GPU regression remains unfinished. Cross compilation is not a test pass.
There were recurring undervoltage events and filesystem corruption. Do not infer a specific hardware
root cause or clear the failure record just because a fresh binary links.

Inspect first. Do not run tests while current undervoltage/throttle/temperature flags are set.
Historical flags also block tests by default. Only after the human has corrected the power supply
and current status is stable may `--allow-historical-throttle` be used to acknowledge old events.
Elapsed time alone is not evidence that the power problem was corrected.

```sh
bash /home/ss/opt/prism-wsl-tooling/pi-test.sh
bash /home/ss/opt/prism-wsl-tooling/deploy.sh --mode dev \
  --test contracts_smoke --test animation_timeline_test --test theme_compiler_test
PRISM_COMMIT=$(git rev-parse HEAD)
bash /home/ss/opt/prism-wsl-tooling/pi-test.sh inspect --commit "$PRISM_COMMIT"
bash /home/ss/opt/prism-wsl-tooling/pi-test.sh test --commit "$PRISM_COMMIT" --name contracts_smoke
bash /home/ss/opt/prism-wsl-tooling/debug.sh --commit "$PRISM_COMMIT" --name theme_compiler_test
```

Deployments go to private tmpfs directories at `/dev/shm/prism-wsl-ss/prism-wsl-test-<full-commit>`.
They do not replace installed programs or start/stop the real compositor service.
SHA256, ARM64 ELF and direct shared-library availability are checked after transfer.
Deployments disappear at Pi reboot; source and build artifacts remain in WSL.
Tests have isolated HOME/XDG/cache/temp paths, bounded runtime/output, and disabled core dumps.
GDB captures SIGILL, backtraces, registers and nearby instructions. Its exit code alone is not a test pass.

Only explicitly packaged tests are available remotely. Tests requiring modules, resources, a compositor,
or fixtures need a corresponding staging plan; existing source paths on Pi may still be damaged/old.
The tools do not yet provide a complete native/GPU regression harness. Read the repository test docs
and extend fixture staging before claiming complete regression coverage.

### Relocatable theme and owner-task fixtures

`theme_compiler_test`, `motion_contract_test`, `client_owner_task_motion_test`,
`client_owner_task_presentation_test` and `client_owner_task_paint_test` use the test-only
`tests/fixtures/resource_root.hpp` helper. Resources resolve relative to `/proc/self/exe`:

```text
<build-or-deployment>/tests/<test-binary>
<build-or-deployment>/share/prism/{themes,motions,ui}/...
```

This matches `DefaultThemeRoot()` for these binaries and has no source-checkout fallback.
CMake already stages the authored packages into the build's `share/prism`. The external WSL
packager must copy installed `usr/share/prism/{themes,motions,ui}` into the test deployment's
`share/prism` before computing its manifest. Every copied fixture must participate in file-size
and SHA256 verification after transfer and before each test. Do not redirect these tests to the
old Pi project. The copies are private test-deployment data, not new production install rules.

The motion-package negative cases use `temp_directory_path()` so their writes honor the isolated
`TMPDIR`. This migration covers the five named tests; other tests and native/GPU probes still need
their own explicit fixture/module/argument staging. A successful fresh run of the theme test
records whether SIGILL reproduces; it does not identify the historical corruption's root cause
or replace the full 32-test and native/GPU gates.

The 2026-10-09 initial bounded run on `eab2147` passed 7/7 tests with post-run verification of 87
deployment files. Its WSL evidence is
`/home/ss/build/prism/validation/pi-native-20261009T013531Z/REPORT.md`; this is a unit/CPU subset,
not complete native compositor or GPU regression.

### Owner-task motion regression selection (32 tests)

`tests/suites/owner_task_motion.json` preserves the exact 7b2 selection: the original 27 tests
plus `scene_interaction_test`, `control_value_test`, `slider_test`, `scroll_view_test` and
`scene_gesture_test`. It is a related regression gate, not all 162 current CTest entries.
The list was recovered from the pre-migration session's original selection commands; do not
replace it with an arbitrary set of 32 or combine successful subsets from different rounds.

The three additional clients `client_confirmation_test`, `client_feedback_test` and
`client_owner_file_panel_test` now use the same executable-relative resource helper. Their
production provider code and test assertions are unchanged. Other repository tests outside this
selection may still need separate relocation work.

```sh
bash /home/ss/opt/prism-wsl-tooling/deploy.sh --mode dev \
  --suite tests/suites/owner_task_motion.json
# After deployment, run each selected name with pi-test.sh test and the build's full commit.
```

The WSL packager reads CTest command metadata with `--show-only=json-v1`; this lists commands
without executing ARM64 programs. Selected module arguments must be checksummed artifacts from
that completed build's `tests/` directory; resource arguments must map to staged themes, motions
or UI. The manifest binds their relative paths to each selected test. The Pi runner resolves
arguments under its private deployment and rejects overrides of bound arguments. Missing,
unsupported or unverified arguments fail staging/validation rather than using old Pi files.

Keep manifests, CTest metadata, exact commands, full output, exit/signal/timeout results, tooling
snapshots and post-run checks in WSL validation storage. If the full debug build exceeds available
RAM alongside previous temporary deployments, first archive and verify those deployments' logs
and manifests in WSL, verify their artifacts remain in WSL bundles, then explicitly reclaim only
those owned temporary RAM deployments. Preserve the original Pi project, recovery sessions,
installed desktop and Windows backups. Do not automatically remove deployments in the runner.

A successful 32-test round does not replace the pending real Wayland/GPU Provider14 and Notepad4
regressions. The historical SIGILL record remains useful even when the fresh build passes.

### Round verification and declared per-test dependencies

Use the external WSL suite runner for grouped validation:

```sh
bash /home/ss/opt/prism-wsl-tooling/pi-test.sh suite \
  --commit "$(git rev-parse HEAD)" --suite tests/suites/owner_task_motion.json \
  --output-dir /home/ss/build/prism/validation/<unique-round-directory>
```

A round verifies the entire deployment before execution and again at the end. It binds the
manifest SHA256, build commit and selected names to a private active-round record. Before each
case it verifies only the declared closure: the test ELF, module/file arguments, all files below
directory arguments and implicit authored resources. SHA256, size, path/ELF checks and direct
system-library availability remain active for that closure. System libraries are not copied or
individually SHA-pinned by this mechanism. Font dependencies continue to use the Pi system font.

`tests/suites/owner_task_motion_resources.json` declares the implicit resource roots for all
32 selected tests, including empty lists for tests without package resource reads. Module and
resource-directory arguments come from CTest metadata. Themes depend on the sibling motion
packages, so both roots must be declared. The packager expands these roots into the manifest's
`test_dependencies` and the runner recomputes the closure to reject missing/extra dependency
records. Unknown/legacy declarations fall back to full verification, never an empty dependency
set. Standalone test/debug commands outside a round retain full verification.

The current round's manifest must remain unchanged; closed/expired rounds and tests outside its
selection cannot use the partial check. The host attempts the final full verification even when
a case fails. Missing/failed final verification means the round failed. A changed unrelated file
may be detected when its owning case starts or by the final full verification; it is not guaranteed
to be detected by another case's smaller pre-check. No background hash scan overlaps execution.
The logs separate verification bytes/wall/CPU time from the actual test process wall/CPU time.

During the dependency audit, `theme_protocol_test` was found to retain `PRISM_SOURCE_THEMES`,
which could read the old Pi checkout despite the previous round's passing process exit. It now
uses the same executable-relative `tests::ResourceRoot()` as the other relocated tests. Preserve
the prior round's exit results, but do not treat that old case as evidence of complete resource
isolation. Rebuild and rerun this selection after fixing the path.

## Codex recovery

Main historical conversation: `01a0d876-1ed3-77f0-a9d5-7ee7e550b3b7`.
Session files and the consistent state/history database snapshots were copied to `/home/ss/.codex`.
The same Linux username and source path were retained. Corrupt historical JSON lines were preserved,
not silently deleted. Do not remove the original Pi data or Windows recovery archives.

```sh
cd /home/ss/project/prism-workspace
codex resume 01a0d876-1ed3-77f0-a9d5-7ee7e550b3b7
```

The local Codex launcher supplies a WSL loopback bridge to the existing Windows proxy when needed.
It does not modify the account credentials or system-wide proxy configuration.
Read these instructions and the tooling README after resuming; prior chat statements may refer to
Pi-native paths, stale build artifacts or unfinished tests.

### Isolated real Wayland/V3D Provider and Notepad gates

The two native harnesses now resolve themes from a staged `share/prism` resource root rather
than a source checkout. Their optional `--resources` argument overrides that root explicitly;
the C++ probe's resource argument names this root, not a repository. The default build layout
and the private deployment layout are identical. No old Pi source or build cache is consulted.

```sh
bash /home/ss/opt/prism-wsl-tooling/deploy.sh --mode dev --native-owner-tasks
bash /home/ss/opt/prism-wsl-tooling/pi-test.sh suite \
  --commit "$(git rev-parse HEAD)" --suite tests/suites/native_owner_tasks.json \
  --native-owner-tasks --output-dir /home/ss/build/prism/validation/<unique-native-round>
```

This explicit dev staging includes the completed build's compositor, both probe ELFs, the
Provider fixture DSO, the actual Notepad package, harness scripts and themes/motions/shared UI.
Probes remain outside installation rules and production packages. The native action requires
an active verification round and manifest-bound arguments and timeout (270 seconds Provider,
150 seconds Notepad); ordinary unit tests retain their 60-second maximum. Each gate verifies
only its declared dependency closure; the round verifies all deployment files before and after.

Each harness creates its own private Wayland socket, headless GLES compositor and test files,
selects the V3D render node, exercises virtual pointer/keyboard protocol input, records actual
worker adoption and pixel commits, and reclaims the compositor. Provider covers 14 scenarios;
Notepad covers 4 actual business/file/close flows. Exit status, scenario coverage, adopted
receipts and compositor reclamation must all pass. Archive the complete native JSON and logs
in WSL; successful cross compilation alone is not a result. These gates do not approve visual
appearance, all themes, touch input, animation FPS or the installed VNC session.

Native harness runtime directories must use a short private path inside the owned RAM root.
Putting the Wayland socket below a full commit/round/evidence path exceeds AF_UNIX path limits.
The native runner uses the same private tmpfs root for TMPDIR; each harness still creates its own
private temporary directory. Unit-test HOME/XDG/temp isolation remains unchanged.

The test deployment archive must also preserve installed directories, including empty application
`assets/` directories. Package validation canonicalizes that declared assets path even when an
application currently has no assets. A file-only archive loses this directory and prevents shell
startup. The external packager records directory paths, archives them explicitly, and the target
checks their existence and containment. Empty directories are runtime package structure, not tests.

### 2026-10-09 real Wayland/V3D recovery result

Commit `1228fc63dc8fe0c04cf6c809b57b997bbaf47b36` passed Provider14 and Notepad4 on the
actual Pi in one final round `20261009T024941Z-eab14efeae01`. Both native compositors report
`V3D 4.2.14.0`, with real protocol pointer/keyboard events, adopted input/presentation metadata,
Notepad business file IO and WM-close/feedback recovery. Full pre/post checks passed for all 105
files (516,894,361 payload bytes); per-gate SHA checks used the declared dependency closures.
Both native gate compositors were reclaimed. Native theme was Square Light, not all themes.

The probes recorded 328 opening and 160 closing adopted intermediate samples, with 20 complete
cycles across scenarios. These are adoption observations, not an FPS benchmark. Original failed
socket-path and incomplete-directory attempts remain archived; both gates were rerun after the
packaging fix. Production C++ was unchanged. The preceding related CPU/SDK gate remains its
separate successful 32/32 round; fresh success does not diagnose historical SIGILL/corruption.

Report and raw evidence: `/home/ss/build/prism/validation/pi-native18-20261009T023236Z/REPORT.md`.
Actual Notepad and shared file-panel screenshots were captured in Glass Dark and Square Light
from an independent bounded localhost 5901 preview. During the final Windows connection check,
Pi SSH/Ping stopped responding; a working Windows end-to-end connection and cleanup after that
disconnect are not confirmed. Original VNC 5900 and installed packages were not replaced.
The full 7b3 environment-change/damage/fallback matrix and user visual approval remain pending.


The user subsequently restored connectivity. Uptime confirmed a reboot, so the exact WSL-held
verified checkpoint archive was restored to a new private RAM deployment, with all 105 files
verified again. Current power flags were 0x50005; the user's earlier explicit instruction to
proceed was recorded with `deploy --acknowledge-current-power`. This exception permits only
RAM deployment, preserves memory/load checks, and cannot authorize the native/test/debug actions.
The completed 18 native scenarios belong to the earlier 0x0 round; they were not repeated under
these flags. Restoration does not promise that hardware or filesystem damage is impossible.

The new isolated localhost 5901 preview and Windows SSH tunnel are up; Windows returned the
RFB protocol banner and fresh Notepad/shared-file-panel screenshots and input checks succeeded.
The approximately one-hour preview remains distinct from the original 5900 desktop. User visual
approval and performance acceptance remain separate; see the report's recovery section for logs.

The user has now confirmed the restored Windows TigerVNC 5901 Notepad view and operations as
normal: shared file panel, fonts/spacing/buttons, Cancel, text input and reopening Save as.
This scoped visual/interaction review passed; full 7b3 matrix and performance acceptance remain.

### 2026-10-09 physical DRM preview for 7c1

The Pi now has an HDMI display. A private working-tree runtime snapshot from the completed WSL
7c1 build runs directly on seat0/tty8, using DRM/libinput and V3D 4.2.14.0. The physical output is
HDMI-A-1 at 1920x1080/60Hz; both WM and Notepad report the hardware renderer. This refresh mode
is not an animation FPS result. No new VNC preview or persistent installation was used.

The transient service is bounded to two hours; existing installed programs, the old project and
remote session are preserved. Runtime files live in private tmpfs, including short socket paths
and empty assets directories. Before/after startup checks passed for 76 files, 18,808,535 bytes.
Power was 0x50000 with current flags zero. Tint Dark exercises the existing default projective
recipe; Glass backdrop export still falls back immediately. The user chose to retain this version
as the next development baseline; no additional per-case visual or FPS result was supplied.

Evidence and explicit stop/VT restoration commands:
`/home/ss/build/prism/validation/physical-2fb9bf89ba34899a-20261009T041557Z/REPORT.md`.


### 2026-10-09 D5b typed preparation and owner model contracts

WSL GCC14 full build completed with 239 ARM64 ELF artifacts. The new target gate ran on the Pi
in parallel with that full build; the same frozen source then passed 52/52 relevant native CPU gates.
The private RAM payload verified 70 files / 120,571,474 bytes before and after the round, with only
case dependencies checked before each case. No installed desktop/service, original checkout, old
build cache or Windows backup was replaced. The user-authorized current-power acknowledgement is
recorded explicitly in the private runner, without changing global tool defaults; health samples are
retained. This is not full CTest, Wayland/V3D, visual or animation FPS acceptance.

Evidence: `/home/ss/build/prism/validation/dsl-preparation-b601b442c524bbda-20261009T130929Z/REPORT.md`.
Frozen source: `b601b442c524bbda12a7af51853349306aef10058e58d45da32aae4d5d90d510`.
Only Markdown evidence was added after acceptance; non-Markdown inputs were verified unchanged.
A later deployment needs a fresh build record including those documentation changes.

### 2026-10-10 D7b2a registered layout and published critical composition

WSL GCC14 full build completed with 247 ARM64 ELFs. Final focused Pi 4/4 ran in parallel
with the full build, followed by 63/63 related native CPU gates against the same frozen source.
Round pre/post verification matched all 82 files / 154,660,722 bytes; per-case checks used only
declared dependencies. Registered Slot/Layout, typed LoadPlan composition, static source/selector
identities, shared source and pack container changes, model constraints, inert animated placeholders,
cancellation, budget failures and complete lease release passed. All final case power samples were
0x50000 with current flags zero. Earlier failed focused attempts and an interrupted initial full
build are retained; one focused attempt recorded 0x50005 under the user's explicit RAM exception.

Only completed D7b1/D5b private RAM snapshots were removed after confirming complete WSL archives,
successful results, manifest identity and no live process references. Formal services, original Pi
checkout/cache/sessions and Windows backups remain untouched. Production Host/package migration,
independent Wayland/V3D/physical display and FPS acceptance are outside this gate.

Evidence: `/home/ss/build/prism/validation/dsl-frontend-composition-387350d18bcfc4db-20261010T042302Z/REPORT.md`.
Frozen source: `387350d18bcfc4dbd06751c668c7ae7476bd44c9d4424b636a67e426ffc626f6`.
Post-acceptance changes are Markdown only; the report records non-Markdown verification.
A future deployment must rebuild to bind the updated complete source fingerprint.


### D7b2b package frontend and production Host integration (2026-10-10)

GCC14 ARM64 full build produced 248 ELF artifacts. An immutable private RAM snapshot on the Pi
passed **74/74** related gates while WSL repeated the full build: 71 CPU/SDK tests and three
isolated hardware Wayland/V3D gates (18 async Host, 14 owner/provider, four real Notepad scenarios).
All private WMs were reclaimed. Package manifests, seven applications and the standalone starter
use the module frontend contract; production Host no longer selects an old parser on failure.

Round-before/after hashing matched 239 files / 253,614,998 bytes; each test checked only declared
inputs. Final power samples were 0x50000/current_flags=0. The user's explicit private RAM power
exception was retained without changing default tooling gates. Formal services, desktop, original
Pi checkout/cache/sessions and Windows backups were untouched. Completed private snapshots were
cleaned only after WSL archival and process/reference checks; two failed rounds were additionally
read back in full, verified against their manifests/results, and archived before RAM cleanup.
All failed build/test evidence remains available in WSL.

Native tests exposed and fixed required-model initialization at staged/synchronous Scene creation
and feedback replacement. Feedback adoption and countdown now obey the restoration input barrier;
unit coverage and native Notepad recovery verify that clicks are admitted after restoration.
This gate does not establish physical display appearance, animation FPS, startup speedup or RSS peak.
Theme/motion/shared panel author entrypoints and author tools remain D7c; physical display/cost D8.

Evidence: `/home/ss/build/prism/validation/dsl-host-frontend-72bd187f0a02b96a-20261010T071145Z/REPORT.md`.
Frozen source: `72bd187f0a02b96aa5c626343fc51a1c468d56ede47724ddea642f52053ec2c5`.
The report records the final full build, complete native artifacts and Markdown-only follow-up proof.
A future deployment must rebuild to bind the updated complete source fingerprint.
