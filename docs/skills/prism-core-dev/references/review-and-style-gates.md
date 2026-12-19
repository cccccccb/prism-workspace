# 内核代码自动自审命令与 Code Review 检查清单

> 配套技能：`prism-core-dev`。每次提交给用户复审前，**必须**先跑完本页的 3 条自审命令，提前清零所有低级违规。

---

## 1. 一键自动化自审命令（直接复制运行）

### 1.1 排版、800 行与 `goto` 官方门禁
```bash
python3 tools/check-code-style.py --format && python3 tools/check-code-style.py
```
- 必须看到：`Code style checks passed.`

### 1.2 针对本次改动目录的强规则扫描（行数 / 内联字符串比较 / Lambda / `goto`）
将下方 `<TARGET_DIR>` 替换为本次改动模块（例如 `prism/mcp`、`prism/svc`、`prism/lumen`）：
```bash
python3 -c '
import glob, re, sys
target = "<TARGET_DIR>"
failed = False
for path in sorted(glob.glob(f"{target}/*.[ch]pp") + glob.glob(f"{target}/*.[ch]")):
    lines = open(path, encoding="utf-8").read().splitlines()
    raw_cmp = [(i+1, l.strip()) for i, l in enumerate(lines) if re.search(r"[!=]=\s*\"", l)]
    lambdas = [(i+1, l.strip()) for i, l in enumerate(lines) if re.search(r"\[[^\]]*\]\s*\(", l)]
    gotos = [(i+1, l.strip()) for i, l in enumerate(lines) if re.search(r"\bgoto\b", l)]
    too_long = len(lines) > 800
    print(f"{path}: {len(lines)} lines, raw_str_cmp={len(raw_cmp)}, lambdas={len(lambdas)}, gotos={len(gotos)}")
    if too_long or gotos:
        failed = True
    for ln, txt in raw_cmp:
        print(f"  [CHECK raw_str_cmp] L{ln}: {txt}")
    for ln, txt in lambdas:
        print(f"  [CHECK lambda]      L{ln}: {txt}")
sys.exit(1 if failed else 0)
'
```
- **人工逐条核对输出的 `[CHECK ...]`**：
  - `raw_str_cmp`：业务逻辑中必须为 **0**（只允许在唯一解析表或 DTO 反序列化边界出现）。
  - `lambda`：仅允许局部同步短算法（≤ 10 行）；凡是存入成员、跨帧、异步回调或事件监听的，一律改成具名结构体或 `std::bind_front`。

### 1.3 双架构编译与现有测试回归
```bash
# WSL x86_64
cmake --build /home/ss/build/prism/wsl-x86_64 -j8
ctest --test-dir /home/ss/build/prism/wsl-x86_64 --output-on-failure

# ARM64 Pi 4B 交叉编译（替换 <target> 为改动目标或省略编全量）
cmake --build /home/ss/build/prism/dev --target <target> -j8
```

---

## 2. 人工 Code Review 必查 6 问

1. **单一契约**：是否无故新增了 `v2` / 兼容回退分支 / 历史兼容结构体？（有则立刻删除，直接统一迁移。）
2. **数据驱动**：是否有本应放在 `resources/` 的说明文案、配置表或提示词被写死在 `.cpp` 中？（有则外置。）
3. **类型驱动**：是否有用字符串表示状态/命令/操作类型并在多处比较？（有则抽成 `enum class` + 唯一边界解析表。）
4. **JSON 边界**：是否有用 `nlohmann::json{{"a", ...}}` 到处拼装协议包或 `json["key"]` 散落在业务里？（有则收口为 typed DTO。）
5. **函数可读性**：每个函数是否按“校验 → 准备 → 处理 → 提交 → 清理”用空行分段，无大块嵌套？
6. **边界与合规**：是否未改动 `AGENTS.md`、未未经许可增删 `tests/`、未在 WM 中掺杂应用专属分支？
