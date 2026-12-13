# M1 独立语言回归 — 当前状态

- **状态：`M1_INDIVIDUAL_LANGUAGE_REGRESSION_PASS`**。固定身份下 17 个独立用例实际执行 17 项：PASS 17、FAIL 0、NOT_RUN 0；逐项退出码、原始 stdout/stderr 路径与 SHA、执行顺序及身份复核见 [`rg3/batch-20261210T192043547551Z-e2952d16`](../../build/m1-regression/rg3/batch-20261210T192043547551Z-e2952d16/)，特别是 `summary.json`、`seventeen-case-verification.json` 和 `sha256-manifest.json`。
- RG1、RG2 各 7/7 PASS；RG3 的 English QWERTZ、Dvorak、AZERTY 各独立一次 PASS，退出码均为 0；原输入 `hell`、候选及最终宿主全文 `hello` 断言不变。无重复计数或替代用例。
- 三批源码 SHA-256 一致：`fe19a718c2008d9a4e476cf2cf95387eccaa25aaf5cb4f2b6fa06eb0b03e775f`。测试 EXE、direct-sink 测试 DLL、正式 DLL、Rime、英文词典、CMakeCache 和资源集合的 SHA 均与 RG1/RG2 冻结身份一致；未修改运行时/测试源码，未重新构建。
- 历史 Japanese Romaji 自然故障继续是 **OPEN FINDING / ROOT_CAUSE_NOT_PROVEN**：原始失败实际退出码 14，原始 stdout SHA-256 `ab5e6c32dfcb1338f7aee5b5576252e2a48f1c3a5f2de32252b2829000f9d378`；保存位置为 `build/m1-fix-247/continuation-20261205T183457765768Z/final-series/single-08-ja-romaji/`。本轮未重跑或宣称修复。
- FIX-248D3-R2 的受控确定性焦点恢复测试历史记录为一次、退出码 0；构建退出码 0，原始日志 SHA 已核验。本轮不重复执行该测试。
- **范围限制：**本状态只表示当前冻结身份的 17/17 独立语言回归通过；不表示正式 multilingual CTest、Windows M1 或 Public Beta 通过。上述门禁均未运行。
- **下一轮：**按另行批准的阶段范围继续正式 Windows/M1 验收；Romaji 自然故障仍须先取得并证明其自然失败根因。本轮到此停止。
