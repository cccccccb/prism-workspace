# Project development rules

Read [docs/CODING_STYLE.md](docs/CODING_STYLE.md) before changing production code.

- Use the repository `.clang-format` with clang-format 19; do not introduce Qt APIs or dependencies.
- Do not use `goto`. Keep lambdas short and synchronous; use named functions, members or callable
  objects for stored callbacks, asynchronous work and substantial processing.
- Serialize JSON through typed structures at the protocol boundary. Do not extract JSON fields by
  searching text or assemble JSON documents with string concatenation.
- Every owned production C/C++ source and header must contain at most 800 physical lines, including
  comments and blank lines. Split by responsibility. Tests, third-party and generated files are exempt
  from the line limit.
- Separate validation, preparation, processing, submission and cleanup with meaningful blank lines.
- Run `python3 tools/check-code-style.py` and the tests relevant to changed behavior. Keep tests and
  probes out of production sources and packages.

## Pre-release development

Prism has not published a Release. Maintain one current development contract: do not add or bump
product, SDK, module API, grammar, schema, package or ABI versions for internal refactors. Migrate
producers, consumers, resources and tests together; do not add historical compatibility layers.
Keep existing version values and required external protocol checks. Runtime generations, sequences
and content hashes remain necessary identities. See [docs/RELEASE_POLICY.md](docs/RELEASE_POLICY.md).

For Prism application, UI, and desktop operation work, use the project skills under
`docs/skills/` (symlinked in `.agents/skills/`):
[prism-lumen-ui](docs/skills/prism-lumen-ui/SKILL.md) (Lumen `.prism` UI & visual scale),
[prism-app-backend](docs/skills/prism-app-backend/SKILL.md) (C++20 business modules, `prism_backend_sdk`
& starter), and [prism-desktop-operator](docs/skills/prism-desktop-operator/SKILL.md) (`prism-mcp`
desktop operations). See [docs/README.md](docs/README.md) for the full document index and read only
the references needed for the task.

## WSL ARM64 development environment

Read [docs/WSL_ARM64.md](docs/WSL_ARM64.md) before building, deploying or testing on the Pi.
Compile in WSL with the GCC 14 ARM64 toolchain; use Pi only for bounded native testing/debugging.
The prior 31/32 result, SIGILL and unfinished GPU/native regression remain open.
Do not run target tests until recurring power warnings have been addressed.

## WSL artifact housekeeping

Before each new development step, inventory WSL artifacts and clean obsolete expanded build,
packaging and validation copies using [docs/WSL_ARTIFACT_CLEANUP.md](docs/WSL_ARTIFACT_CLEANUP.md).
This routine cleanup is authorized; do not request confirmation again for the documented scope.
Protect the current build and its complete manifest, toolchains/SDKs, source/tests, latest validation
evidence and original logs/traces. Verify a retained archive before deleting a duplicate payload;
archive and verify unique historical debug artifacts before removing their expanded copies.
Never apply this cleanup to Pi, Windows backups, repository history or source test files.

## Testing Guidelines

禁止过度防御性测试，测试仅在用户强调更新大版本是才编写全量测试用例，禁止小功能修改，小需求变更调整原有测试用例，
也禁止未调整版本号时的用例增加和删除，所有测试用例创建和验证都需要经过用户允许。进行大版本调整时，测试用例需重写
摒弃并删除原有所有用例，验证文档和数据内容，用最简单，最有效的测试用例方式重写。避免增加一个新功能就增加一堆用例

## 代码设计实现规范

当用户拍板设计稿或者用户的描述中，如果存在用户未提前说明和告知的设计规范部分，不得为了达到实现效果，随便做一个敷衍，妥协
的版本，禁止一切实现某种用户达到的效果时，不告知风险强行使用繁重且效果更差的方式。如果在代码实现和效果确定过程中，发现
某些内容可以经过完善的设计而做得更好，同样也需要在后续的总结阶段，告知用户，经用户拍板后才能进行代码实现，禁止自己自由发挥。

当用户要求对某些需求和优化内容进行设计时，需要以OS的角度，进行职责分层设计，禁止只考虑当前需求而不充分考虑框架设计，架构设计，
职责边界等内容，禁止为了配合其他代码规范的规则，行数限制等其他原因而不考虑或者放弃考虑对结构解耦的设计。在需求设计和代码实现过程中，
这条规则高于其他所有优先级的规则。 

每次编码之前，都需要反复考虑自己的这份实现是否符合OS级的职责分层，是否将可以独立的插件/服务耦合进了一些通用的模块内，
如果有则需要反复重新考虑禁止不遵循规则直接开工，如果有需要和用户一起确认的内容，立即停止开工，将想法和思路重新反馈给用户进行决策。
每次编码完成，对已修改的源码，进行上下文的系统复核，如果发现仍有上述违背规则的行为，如果内容较少需要修改完成再反馈结果，
否则需要在最后的结果中明确强调此类行为。

## 特殊规范

不要把用户许诺和强调的部分写进本文件，本文件的修改需要经过用户同意，避免增加未经许可的内容。


