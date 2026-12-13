# M1 FIX-248C — Japanese Romaji Minimal Root-Cause Repair

最终状态：**ROMAJI_FIX_BLOCKED**。根因状态：**ROOT_CAUSE_NOT_PROVEN**。

2026-12-07（Asia/Taipei）。本轮在证据复核门槛停止产品修复，仅交付三份报告的更新。
最新 FIX-248B 实际结论为 `NOT_REPRODUCED`，三个独立单项均退出 0，没有证明历史失败根因。
因此任务前置条件“FIX-248B 已取得根因分类”尚未满足；按本任务“根因尚未证明，不允许直接
修改产品运行时代码”执行。没有实施推测性修复，也没有新的修复后三次运行，不能标为
`ROMAJI_FIX_PASS`。这里的阻塞是证据不足，不是缺少修改授权或工具。

## 1. 环境、工作树及候选

实测 Windows NT 10.0.26300 x64、Windows PowerShell 5.1.26100.9818、Python 3.14.3，
时区 Taipei Standard Time（UTC+08:00）。本轮未构建，未重新探测编译器或运行桌面测试。
身份采集与证据输出均在既有工具下完成，没有安装软件、提权或修改系统配置。

会话默认附带的 OneDrive 工作树位于历史 R0/R1、HEAD `3401bf40…`，没有 A/B 报告。
通过 `git worktree list --porcelain` 找到 A/B 报告及其实际产物所在的已登记工作树
`D:/EpoGO`，随后使用明确的路径和子进程 cwd 复核该候选。没有向原工作树写入文件。
实际分支 `codex/windows-usable-m1`，HEAD `df2144af0218fa79f5fa68904bd0be77fd000590`。

本轮证据根（下称 E）：

```text
build/m1-fix-248/248c/review-20261206T235813067561Z-ccade5e4/
```

身份重新调用 `tools/product/build_identity.ps1:Get-ProductSourceIdentity`，没有从旧报告
照抄后当作本轮计算。该函数在 `:49` 定义 Runtime 范围，在 `:74`、`:84` 分别构造
Repository 和 Runtime 摘要。入口实际候选是
`df2144af0218fa79f5fa68904bd0be77fd000590+dirty.66268d340726`，607 个 Runtime 输入。

| 身份项目 | 本轮入口重新计算的 SHA-256 |
| --- | --- |
| Runtime | `66268d34072686c8b3ee20c2a663a138e7c8dbd7d85d1b066a2ebe3aaa410f82` |
| Repository，三份报告更新前 | `baedcae3633dca27bf95bc7a6f5de8e266b262dae9be0063ecd94fde8b70a192` |
| Test EXE：`build/m1-product/product/bin/epocanva_product_sink_tests.exe` | `e4feb7131a20703e6020c4701b8b5b4c523b90f0a0ba8017d52c1603d1fbf15d` |
| Product DLL：`build/m1-product/product/bin/epocanva_tsf.dll` | `c012dba39827aae3859c8cd711a268c06120fa3a97271b5353da9a73c6afac35` |
| 实际诊断加载的 `epocanva_tsf_direct_sink_test.dll` | `8e1717a021f9f45ad11944b8b225ec5d4fcb470b1926fb6768ac9720a21253e7` |
| Rime DLL：`build/librime-english/rime/install/lib/rime.dll` | `fcd61cc5005517a6a57b893e9e73c8ca8ec38f08dd02ab5d41536ed8687437a9` |
| 词表：`build/product-data/epocanva_en_alpha.tsv` | `6e46587d8029d8c9cf17b20d33983d051caa6e5e70a3da6573707d25400aae6b` |
| 61 项语言资源集合 | `f588f5574dad3028004fbb2b5b351f6c7152b8a22ac9159b820c577427221e9e` |

以上与最新 B 的 `delivery-identity.json` 一致。资源集合按 A/B 原算法，递归枚举
`data/product` 和 `build/product-resources/product/data`，以 Windows Python Path 排序，
对 `repository-relative-POSIX-path + TAB + file-SHA256 + LF` 的 UTF-8 字节求摘要。
英文 TSV 单列。逐文件 SHA、字节数、源身份和 CMake cache 摘要保存在 E 的身份 JSON。

三份报告改变 Repository 摘要。**交付后的 Repository SHA 以 E/delivery-identity.json
为准**，不将入口值写成最终值，也不在被摘要的报告里嵌入自身的交付摘要。
本轮不重新 configure、不改缓存内历史 build ID、不生成新的正式产品收据。

## 2. 先复核证据：前置条件不成立

已读取 [FIX-248A](M1-FIX-248A-ROMAJI-DIAGNOSTICS.md)、
[最新 FIX-248B](M1-FIX-248B-ROMAJI-REPRODUCTION.md)、原始失败 stdout/command，
以及最新 B 三份完整 stdout、命令、退出记录和身份记录。

| 证据 | 实际内容 | 对本轮修复的意义 |
| --- | --- | --- |
| A，报告第 3–5 行 | `ROMAJI_DIAGNOSTIC_BUILD_PASS`；`ROOT_CAUSE_NOT_YET_PROVEN`；只构建诊断版本 | 没有提供已确认故障层 |
| 最新 B，报告第 3–5 行 | `NOT_REPRODUCED`；`ROOT_CAUSE_NOT_PROVEN`；三次单项退出 0 | 有成功轨迹，没有新的失败因果链 |
| B 本批次 `prior-report.md` 第 5 行 | 较早版本同样保留 `ROOT_CAUSE_NOT_PROVEN` | 较早关于焦点的推断也不能当成已证明根因 |
| 原始 FIX-247 失败 | 菜单超时，真实退出 14 | 证明旧 EXE 的断言能失败，不证明当前诊断版本下的故障根因 |
| 当前源码和产物 | 与最新 B 交付身份一致 | 没有另一个已修复候选可直接进入修复后回归 |

原始失败目录为：

```text
build/m1-fix-247/continuation-20261205T183457765768Z/final-series/single-08-ja-romaji/
```

`command.json` 的实际测试退出码为 **14**。`stdout.log` 为 13799 字节，SHA-256
`ab5e6c32dfcb1338f7aee5b5576252e2a48f1c3a5f2de32252b2829000f9d378`，本轮重新核验一致。
原始行号（1-based）：

- 第 19–20 行：ready-success 时 Win32 HWND、DM、栈顶 Context 相符，`engine_ready=1`、
  `bound=1`、`observer_published=1`。
- 第 22 行：`text stays with the host`。没有全文和选区回读，不能推出 Host 全文确为 `nihon`。
- 第 23–24 行：`open=0 items=0 token=0 input=0 expected_token=5 phase=0 bound=0 engine=1`，
  随后菜单断言失败。这里 token/input 的数值单位是 UTF-16 code units，不是宿主全文大小。
- 第 25–27 行：已进入关联恢复；首次 focus 为空、GetFocus 无 DM 的采样位于恢复调用之后。
  该读数不能倒推输入期或等待期的焦点状态。

旧日志可确定 ready 后到超时之间发生了绑定状态变化；不能区分 Host 输入错误、Win32/TSF
焦点变化、Observer/Coordinator 生命周期、宿主编辑触发撤销、后端调度或发布链问题。
没有失败现场的 loss reason，也没有能直接归因的后端/Fusion 轨迹。

## 3. 最新 B 的三次记录：本轮只复核，不计作修复后运行

B 的批次根为：

```text
build/m1-fix-248/248b/reproduction-20261206T233635441720Z-7cd08bb0/
```

本轮从原始 stdout 重新提取每次 11 个 A–G 阶段，并核对 `command.json`、`exit-code.json`、
原 stdout/stderr 摘要、独立 run-root 标记及原身份不变记录。三次 Runtime、EXE、Product DLL、
direct-sink DLL、Rime 和资源 SHA 与第 1 节当前重新计算值相同。三次命令中的 Repository
为 `dcc38a423d1cf0bbadb34040d68ced74c093a7f83cc5b62895e5edb90a97512e`，属于 B 报告更新前；
它不等于 B 交付后或 C 更新后的 Repository。完整原 argv 原样保存在
E/historical-b-runs-reviewed.json，不将其标为本轮执行命令。

| B 历史运行 | 原测试退出码 | 原耗时 | 输入后完整宿主全文 | 选区双端，UTF-16 code-unit offset | 显式选择后完整全文 |
| --- | ---: | ---: | --- | --- | --- |
| run-1 | 0 | 5.941393 s | `nihon`，5 个 UTF-16 code units | 5 / 5 | `日本`，2 个 UTF-16 code units |
| run-2 | 0 | 6.708644 s | `nihon`，5 个 UTF-16 code units | 5 / 5 | `日本`，2 个 UTF-16 code units |
| run-3 | 0 | 6.847947 s | `nihon`，5 个 UTF-16 code units | 5 / 5 | `日本`，2 个 UTF-16 code units |

B 三份 stdout 的重新计算摘要分别是：

- run-1：`4c8efc90aa437607764ae284c5c132aa1e7ac12b16adbb4d81e7f7ca89bba4c3`。
- run-2：`d2ae98e2a5425e2a7d903cf0601a0821fe196c365b3aad8d2516a17b8c7b867b`。
- run-3：`f54c39411b93e53b38a338bea3570468a15475be5e8ae3e8d8f2545fe6626584`。

三次 E 阶段全文和四条输入/selection 断言均正确。B–G 离散采样的 HWND、原 DM 和原 Context
均匹配，coordinator bound=1、generation=1，target losses 和 binding invalidations 为 0。
G 阶段 token/input 都是 5 个 UTF-16 code units，快照 version=2、7 项，显式选择成功。
readiness 期间发生过清空焦点并由既有逻辑恢复；没有采集触发者，不能定为外部抢焦点。

实际公开候选为：

```text
[0] kind=0 text=nihon
[1] kind=5 text=日本
[2] kind=5 text=にほん
[3] kind=5 text=に本
[4] kind=5 text=2本
[5] kind=5 text=二本
[6] kind=5 text=ニホン
```

源码溯源进一步确认：实际 staged `build/product-resources/product/data/backend/resources.tsv:6`
为 profile 4、Japanese、ROMAJI 输入、KANJI 输出，并指定带 SHA 的 `ja/model.tsv` 与
`ja/lexicon.bin`。ABI 的 Japanese=4、ROMAJI=4、KANJI=5 分别定义于
`engine/include/epocanva_backend.h:19`、`:31`、`:237`。`backend_api.cc:611` 构造 Japanese
Decoder，`:615` 按期望 SHA 加载转换词典，`:346` 用 RomajiComposer 构造读音，`:982`
实际调用 Decoder::Convert，`:987` 将返回 surface 标为 conversion。词典校验与读音搜索在
`engine/japanese_decoder/japanese_decoder.cc:52`、`:99`，Mozc 派生资源来源检查在
`tools/backend/stage_resources.py:568`。这是实际数据驱动的日文后端路径；这里的日文转换
来源不应写成 Rime 生成 `日本`。Rime DLL 的身份作为产品依赖另外核验。

候选数据经 `product_test_seam.cc:260` 的文本读取和 `:285` 的 kind 读取来自产品候选快照；
预期 `日本` 用于断言和查找实际候选，不作为返回候选注入产品。后端公开结果经过
`engine/backend/backend_api.cc:1158` 的 Fusion Merge 和 `:1182` 的 Publish。
B 日志中的 version/context/generation/caret 与当前 token 关联，能证明公开转换结果及最终
宿主文本；它没有独立的 backend dispatch、Decoder 原始候选数或 Fusion 内部专属计数。
这些字段在诊断输出中仍为 `unavailable`，没有用 legacy suggestion 为零推断后端没运行。

`candidate_menu_open` 的实现是 `product_test_seam.cc:93` 的 `candidates.valid`。
`text_service_controller.cc:1288` 的 UI 呈现还有额外门控。因此 B 的 `G-menu-success`
证明原单项菜单等待契约满足，**没有证明实际 popup HWND 可见**。本轮没有测量或补造这项结果。
三份原日志均为 `DIAGNOSTIC PASS (not formal acceptance)`，不改称正式产品验收。

## 4. 当前实际 diff、修复选择与本轮修改

对 HEAD 的现有 tracked diff 已保存为 E/entry-complete-tracked.diff，暂存区 diff 为
E/entry-index.diff。所有 cached/untracked 源文件的入口路径、字节数和 SHA 在
E/entry-source-files.json。现有变更包括：

- 既有 `composition_writer.cc` 的右边界保护与对应 `composition_tests.cc` 四个负控。
  这是早先的 token 替换缺陷修复，与本次 Romaji 菜单超时没有已证明的因果关系。
- FIX-247 的宿主焦点观察、受限恢复、readiness 和旧 candidate identity 诊断。
- FIX-248A 的 A–G 诊断、`nihon` 全文/选区断言，以及只读 binding seam。
- 既有桌面入口预检/Python 选择和相关回归脚本，及历史架构、产品范围、报告文档。

独立只读检查确认当前 sink/seam 代码匹配 A 的 after 快照，没有后来增加的 Romaji 修复。
测试仍用 profile **4**、`nihon → 日本`、kind **5**；现有 readiness 为 180000 ms，
菜单等待为 15000 ms，稳定等待为 8000 ms，最终全文等待为 10000 ms。本轮均未更改。
正式 CTest 注册、其他语言、后端实现及测试 Host 源文件均没有本轮改动。

不能从最新 B 的成功轨迹中选择一个已证实的修复层：Host/焦点/DM/Context/绑定在成功采样中
正确，公开候选存在；历史失败又缺少能够决定分层的现场。因此没有增加输入/菜单阶段焦点
恢复，没有改绑定策略、Japanese Decoder、Rime、Fusion、菜单 token 条件或候选预期。
这也避免把合法的失焦解绑误改成产品继续向旧上下文工作。

本轮仓库文件变更仅为：

1. 新增 `docs/reports/M1-FIX-248C-ROMAJI-REPAIR.md`。
2. 更新 `docs/reports/LOCAL-GBOARD-FIRST-PRODUCT.md`，补入当前阻塞与诊断身份，保留历史成绩。
3. 更新 `docs/reports/LOCAL-GBOARD-HANDOFF.md`，记录证据门槛与未运行范围。

**完整本轮增量**保存为 E/fix248c-complete.diff，包含新增报告全文和两个既有 untracked
报告相对入口副本的全部差异，不能仅用 `git diff` 对 tracked 文件的输出代替。
交付时对 HEAD 的完整 tracked diff 另存 E/delivery-complete-tracked.diff；它包含继承变更，
不能全部归为 C。本轮增量不含任何产品或测试源码。入口两份报告副本保存在 E/before/。

## 5. 实际命令、退出码和未执行测试

所有身份/静态检查子命令的精确 argv、cwd、UTC 时间、完整 stdout/stderr、真实退出码均由
E/scripts/capture_review.py 保存为 `*-command.json`、`*-stdout.log`、`*-stderr.log`。
这些命令没有启动产品测试。

| 命令 | 实际退出码 / 证据 |
| --- | --- |
| `python --version` | 0，Python 3.14.3 |
| `python -I D:/EpoGO/build/m1-fix-248/248c/review-20261206T235813067561Z-ccade5e4/scripts/capture_review.py entry` | 0，宿主工具后台完成通知；E/entry-gate.json 及全部入口身份/检查日志 |
| `git -C D:/EpoGO status --short --untracked-files=all`、`branch --show-current`、`rev-parse HEAD` | 各 0；对应 entry command JSON |
| `git -C D:/EpoGO diff --no-ext-diff --binary`、`diff --cached --no-ext-diff --binary`、`diff --check` | 各 0；入口完整 diff、空暂存 diff 及静态格式核验 |
| `git -c core.quotepath=false -C D:/EpoGO ls-files -z --cached --others --exclude-standard` | 0；入口文件枚举及逐文件 SHA |
| `powershell.exe -NoProfile -ExecutionPolicy Bypass -Command ". 'D:/EpoGO/tools/product/build_identity.ps1'; Get-ProductSourceIdentity -RepoRoot 'D:/EpoGO' \| ConvertTo-Json -Depth 8"` | 0；E/entry-source-command.json，实际绝对工具路径在记录中 |
| `python -I D:/EpoGO/build/m1-fix-248/248c/review-20261206T235813067561Z-ccade5e4/scripts/finalize_capture.py` | 实际子进程退出码及完整日志见 E/finalize-command.json；它调用同目录 capture_review.py 的 `finalize` |
| 交付 source identity、文件枚举、完整 diff、`git diff --check` 和 status | 各自真实退出码见 delivery command JSON；汇总见 E/delivery-verification.json，不作为产品测试成绩 |

入口保护清单包含 **632 个文件**，范围是 A/B 既有证据、原始失败目录、A/B 报告和当前 CTest
历史。交付检查逐文件比较这些字节摘要，同时要求：只改变上述三份报告，Runtime、二进制、
资源集合和 CMake cache 不变。实际比较结果在 E/delivery-verification.json。
E/evidence-files.json 列出本轮证据文件；最终包装器的三个 `finalize-*` 文件在该清单生成后
写入，单独保留。`verification_passed` 是采集/保护核验结果，不是 Romaji 修复 PASS。

| FIX-248C 修复后运行 | 状态 | 新测试退出码 | 原因 |
| --- | --- | --- | --- |
| run-1 | NOT_RUN | 无（null） | 根因未证明，没有修复候选 |
| run-2 | NOT_RUN | 无（null） | 同上 |
| run-3 | NOT_RUN | 无（null） | 同上 |

本轮没有重跑旧 EXE，也没有运行新的 Japanese Romaji、其他语言、任何 CTest、完整 M1、
三轮 multilingual 或 Binding Stress。没有构建、重新部署资源、安装/注册输入法、签发收据，
也没有 commit、push、merge、tag 或 PR。旧失败退出 14 仍保留，不用 B 的后续成功覆盖。

探索中的边界也保留：首次默认工作树的复合只读定位调用在工具层超时，未取得可引用的进程
退出码，未启动测试；读取默认工作树的 FIRST-PRODUCT 报告失败后，通过登记工作树定位到
实际文件。一次按错误目录读取 unified_host_input.cc 失败，实际文件位于 tsf_product。
这些是路径/工具探索问题，不记作产品测试失败或通过。

## 6. 剩余风险与解除阻塞所需证据

1. 需要在当前诊断版本取得一次真实失败，保留 A–G、完整受控 Host 全文和选区、HWND、
   原 DM/Context canonical identity、binding generation、撤销原因和精确事件顺序。
   先确定可重播的故障条件，再区分测试宿主与真实产品生命周期；不能以制造失焦后符合设计的
   解绑来冒充原故障已复现，也不能只凭旧清理日志确定外部抢焦点。
2. 当前没有 Decoder 原始候选、真实后端派发总数或 Fusion 专属计数，也没有 popup 可见性
   证据。公开快照成功和引擎 ready 不足以替代这些测量。
3. 历史失败和诊断通过使用的 EXE/direct-sink DLL 身份不同，A 的诊断也可能改变时序。
   本轮不合并它们，不以三次成功证明不存在间歇故障。
4. 根因确认后才选择最小修复层，并先保留该修复前可失败的证据；随后冻结最终源码、
   Product DLL 和资源 SHA，用三个独立 run-root 连续只跑 Japanese Romaji，任一次失败即停。
   当前没有达到这一步，完整 M1 等后续门槛继续阻塞。

本轮只复核已有固定合成文本日志，没有新增产品内容日志或采集真实用户输入。任务要求输出的
`nihon`/`日本` 限于该受控 fixture；AGENTS.md 第 2 节的一般内容日志禁令不被扩展为允许运行时
记录文本。没有改变本地学习或离线策略。Windows 普通 TSF DLL 的无网络保证仍是架构与依赖
约束；Android 可通过省略 `android.permission.INTERNET` 获得平台限制，二者没有混写。

最终状态保持 **ROMAJI_FIX_BLOCKED**。
