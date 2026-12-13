# M1 FIX-247 — Focus Recovery / TASK C，2026-12-06

本轮状态：**BLOCKED_TASK_A_AND_TASK_B_PREREQUISITES**。TASK C 的通过条件没有满足，
不能签署 `READY_FOR_FULL_M1_ACCEPTANCE`。原始执行证明 TASK A 为
**7 PASS / 1 FAIL / 9 NOT_RUN**，TASK B 三轮均未运行。Binding Stress 因此前置门槛
未启动，测试退出码为 null。本轮没有执行完整 268 项 M1、签发正式收据或构建 MSI/EXE，
没有进行真实安装测试；M1 PASS 和 Public Beta PASS 均未成立。

## 1. 环境与当前候选身份

实际目标是已登记的 `D:/EpoGO` worktree，分支 `codex/windows-usable-m1`。
桌面 OneDrive 工作区仍在 `feat/internal-acceptance-round` / `3401bf40…`，不含本次 M1
候选；通过 `git worktree list --porcelain` 确认目标后，在现有 M1 树核验，没有切分支或覆盖文件。
Windows x64，Windows PowerShell 5.1.26100.9818，Python 3.14.3；后两项由本轮实际预检确认。
CMake/CTest 使用现有 CMakeCache 中的已安装 VS 工具，默认 PATH 不提供 cmake/ctest。
未安装工具、改系统配置、提权或联网获取依赖。

证据根：`build/fix247-task-c-20261206/`。其中 `before/` 为文档更新前的完整工作区快照，
`verification/` 为原始证据重开核验、inventory 和预检，`after/` 为最终修改与身份。

| 身份 | 本轮实测值 |
| --- | --- |
| HEAD | `df2144af0218fa79f5fa68904bd0be77fd000590` |
| 候选 | `df2144af0218fa79f5fa68904bd0be77fd000590+dirty.3f7e17f29bdf` |
| Runtime SHA-256 | `3f7e17f29bdfa05bcf5e67fb01b82454104a0ff7b56775acfcdd52872b758cc5` |
| 更新文档前 Repository SHA-256 | `830ffa8d05c9b99b2050a057af515361a90360029caa0085bd02c779ddc85383` |
| Test EXE：`build/m1-product/product/bin/epocanva_product_sink_tests.exe` | `63dbc8e5ccc3b6c8bdfa3aa57348dd98d59fcf70c1c56cee6d53c91598aff9cf` |
| 测试 DLL：`build/m1-product/product/bin/epocanva_tsf_direct_sink_test.dll` | `975ba8aa5790eb20ed7b76e116e1a0488adeb9cbae76dee6def55b8b125ded1d` |
| Product DLL：`build/m1-product/product/bin/epocanva_tsf.dll` | `c012dba39827aae3859c8cd711a268c06120fa3a97271b5353da9a73c6afac35` |
| Rime DLL：`build/librime-english/rime/install/lib/rime.dll` | `fcd61cc5005517a6a57b893e9e73c8ca8ec38f08dd02ab5d41536ed8687437a9` |
| 英文词表：`build/product-data/epocanva_en_alpha.tsv` | `6e46587d8029d8c9cf17b20d33983d051caa6e5e70a3da6573707d25400aae6b` |
| 语言资源集合，61 文件 | `f588f5574dad3028004fbb2b5b351f6c7152b8a22ac9159b820c577427221e9e` |

正式 `Get-ProductSourceIdentity` 实际退出 0，Runtime 范围有 607 文件。
当前身份、五个文件的实际字节数/SHA 和全部语言资源都与 `final-series/regression-identity.json`
以及 TASK A/B 的冻结失败检查点一致。这证明证据属于当前候选，**不证明测试通过**。
测试实际加载 direct-sink 测试 DLL，不能用 Product DLL 的 SHA 代替它。

Runtime 与 Repository 的定义见 `tools/product/build_identity.ps1:36`：前者包含指定的
源码、工具、测试和资源；后者包含全部 Git 已跟踪及非忽略的未跟踪文件，包括报告。
资源集合按已有冻结 producer 的 Windows Path 顺序，对 `data/product` 和
`build/product-resources/product/data` 递归文件生成相对 POSIX 路径、TAB、原始字节 SHA、LF，
再对 UTF-8 串取 SHA-256。英文词表在这两根目录外，单独绑定。逐文件值在
`verification/binary-verification.json`、`resource-verification.json`。

本轮只更新文档，最终 Runtime 值应保持不变，Repository 值会改变。最终完整值由同一正式
函数保存在 `after/source-identity.json`；不把最终 Repository SHA 回写进其自身参与摘要的报告。
`verification/source-identity.json` 明确只代表更新文档前的冻结身份。

## 2. FIX-247 原始证据逐项核对

以下历史路径以 `build/m1-fix-247/continuation-20261205T183457765768Z/final-series/`
为基准。重新打开原始 `command.json`、stdout/stderr 及命令中的文件摘要，不仅根据报告判定。
本轮审计副本与 SHA 在 `verification/original-evidence-copies.json`，每项命令及真实退出码
在 `verification/independent-cases-verified.json`。

| 检查 | 原始结果及可核对证据 |
| --- | --- |
| 双失焦 | `focus-lifecycle/command.json` 退出 0；参数为 `--diagnostic-prediction-case "ja kana" --diagnostic-focus-loss` |
| 启动期恢复 | `focus-lifecycle/stdout.log` 的 startup excursion、foreign target 拒绝、原 HWND/TSF 身份恢复及 observer/coordinator 重绑定 |
| 已绑定后恢复 | 同日志的 bound excursion、target loss、恢复原 TSF 身份及第二次 bind |
| 失焦旧候选拒绝 | 同日志 `[stale-selection]`：`attempts=0/0 applied=0/0`，无立即或延迟编辑 |
| 旧 version 独立拒绝 | 同日志 `old menu version alone is refused`：当前 generation 2、旧 version 1，零编辑 |
| 旧 generation 独立拒绝 | 同日志 `old generation alone is refused`：当前 version 3、旧 generation 1，零编辑 |
| generation | 同一 `context_id=2`：`old=1 current=2 old_version=1 current_version=3` |
| 最终合成宿主文本 | 同日志 `exact=1 utf16_code_units=2 verified_fixture_text=日本` |
| 独立 17 项 | 真实状态为下表的 7/1/9，不是 17/17 |
| 三轮完整 multilingual | TASK B 三轮均 NOT_RUN；不是三轮 PASS |
| Binding Stress | 本轮 NOT_RUN，无实际测试退出码；旧候选历史 PASS 不移作本轮结果 |

双失焦日志最终标记为 `DIAGNOSTIC PASS (not formal acceptance)`，其实际退出码 0、
stdout SHA 为 `b7bd29473fc2b386995d80f5c7a22d379a453d3dd6b5532dff1c1fb95793cccf`。
它证明受控生命周期和拒绝路径，不能替代第 13 项独立 Kana、真实已安装宿主或完整 M1。

| # | TASK A 独立用例 | 实际退出码 | 状态 |
| ---: | --- | ---: | --- |
| 1 | English next-word | 0 | PASS |
| 2 | English abbreviation | 0 | PASS |
| 3 | English contraction | 0 | PASS |
| 4 | Chinese Pinyin | 0 | PASS |
| 5 | Chinese Pinyin initials | 0 | PASS |
| 6 | French AZERTY | 0 | PASS |
| 7 | French accented | 0 | PASS |
| 8 | Japanese Romaji | 14 | FAIL |
| 9 | Korean Two-set | null | NOT_RUN |
| 10 | Chinese Zhuyin | null | NOT_RUN |
| 11 | Japanese Hiragana | null | NOT_RUN |
| 12 | Japanese Katakana | null | NOT_RUN |
| 13 | Japanese Kana | null | NOT_RUN |
| 14 | Korean Native | null | NOT_RUN |
| 15 | English QWERTZ | null | NOT_RUN |
| 16 | English Dvorak | null | NOT_RUN |
| 17 | English AZERTY | null | NOT_RUN |

第 1–7 项是原有有效独立诊断证据的核验，本轮没有重跑。第 8 项原始退出发生于
`2026-12-05T18:58:00.912911Z`，stdout SHA 为
`ab5e6c32dfcb1338f7aee5b5576252e2a48f1c3a5f2de32252b2829000f9d378`。
原日志明确记录 `prediction-menu timeout: open=0 items=0 token=0 input=0 expected_token=5 phase=0 bound=0 engine=1`
和 `FAILED: 1 check(s)`。当时 token 期望为 5 个 UTF-16 码元，菜单等待失败后没有执行候选选择
和最终全文验证；不能据此断定 `日本` 候选缺失。根因仍待独立诊断，本轮未修改实现或断言。

TASK A 最新接管审计在 `build/m1-fix-247/task-a-20261206T082129339140Z/`：
summary 明确 `acceptance_met=false`，审计程序的退出 0 只代表证据核验完成。
TASK B 在 `build/m1-product/fix247-task-b-preflight-20261206T0839295110294Z-d5d03a7b/`：
原始 `audit-execution.json` 记录退出 **3**；summary 为
`BLOCKED_TASK_A_NOT_17_OF_17_PASS`，三个 round 的测试退出码均为 null，正式 CTest 启动数 0。
没有发现后续 17/17 或三轮完整 multilingual 的原始通过记录。

## 3. Binding Stress 正式定义与本轮停止点

先核对了 `platforms/windows/product/CMakeLists.txt:816`、生成的
`build/m1-product/product/CTestTestfile.cmake:506`，再用当前 Release inventory 取得完整命令。
精确 argv、配置和属性保存为 `verification/binding-stress-registration.json`：

- 正式测试名：`product.integration.sink_binding_stress`；Release 测试 EXE 与 direct-sink DLL
  为上文列出的当前文件，Rime、词表和 data-dir 也使用注册中的原始参数。
- 内部 `TIMEOUT_SECONDS=1800`，CTest `TIMEOUT=1860` 秒；工作目录为
  `D:/EpoGO/build/m1-product/product`，run-root 为 `product/run/sink-binding-stress`。
- 注册没有单独指定 ENVIRONMENT 或 ENVIRONMENT_MODIFICATION。本轮没有更改注册、环境门槛或超时。
- 源码 `product_sink_tests.cc:3413`、`:5885` 固定 50 个顺序宿主生命周期，25 轮英文 next-word、
  25 轮中文 Pinyin；每 3 轮启用异步锁，每 5 轮分别注入 selection-read 拒绝和 scope 读取失败。
  这些是现有异步事件配置，不是另外配置的 N 线程并发测试。
- 源码要求真实 coordinator binding、引擎和队列就绪、当前 token 菜单、预期候选、完整合成宿主文本
  以及 teardown 的 focus association 恢复。旧候选/version/generation 拒绝另有上述双失焦证据。
  不能用源码含断言代替实际压力运行，或把其他 `multi` 模式的并发结果算成本项。

本轮在 TASK A/B 前置失败处停止，**没有执行压力阶段，也没有压力 PASS**；不是降低轮数、
跳过阶段后宣称成功。Context、多 Session、焦点切换、绑定撤销、generation、旧候选拒绝、
资源释放、零丢字、零重复编辑、零跨 Session 污染的最终合并结论仍不能签署。

## 4. 实际命令、inventory 与 Python 预检

本轮实际执行以下步骤。原生子命令的完整 argv、cwd、开始/完成时间、stdout/stderr、
真实退出码和 SHA 见 `before/commands.json`、`verification/commands.json` 与最终 `after/`。

| 实际命令/阶段 | 真实退出码及结果 |
| --- | --- |
| `python -I -B build/fix247-task-c-20261206/scripts/snapshot_workspace.py --repo-root D:/EpoGO --evidence-root D:/EpoGO/build/fix247-task-c-20261206 --stage before` | 0；11 tracked 修改、7 untracked；完整 binary diff、index diff、stat/numstat、逐文件副本及 SHA |
| 正式 `Get-ProductSourceIdentity -RepoRoot D:/EpoGO`，经现有 preserve_git_environment transport 调用 | 0；完整身份与冻结检查点一致 |
| CMakeCache 指定的 `ctest --test-dir D:/EpoGO/build/m1-product -C Release --show-only=json-v1` | 0；268 项 inventory，0 项实际产品测试 |
| `powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File D:/EpoGO/tools/product/verify_m1_desktop.ps1 -RepoRoot D:/EpoGO -PythonExe C:/Python314/python.exe -PreflightOnly` | 0；DESKTOP PREFLIGHT PASS |
| 同一入口不指定 `-PythonExe`，保留 `-PreflightOnly` | 0；默认选中单一 Python 3.14.3，DESKTOP PREFLIGHT PASS |
| `python -I -B build/fix247-task-c-20261206/scripts/audit_prerequisites.py --repo-root D:/EpoGO --evidence-root D:/EpoGO/build/fix247-task-c-20261206` | **3**；显式报告前置阻塞，不是产品测试退出码或 PASS |

两种当前预检都验证 Python 原生探针、Windows PowerShell 5.1、脚本存在/语法及 transport 的
子进程退出 0 和预期退出 23 原样传播。它们在正式 build、CTest、Focus 和收据入口前退出，
证明当前 Python 修复的调用条件仍有效。本轮未重复历史 26 项回归，历史结果不能移作本轮执行数。
完整 M1 正式分支仍在 `verify_m1_desktop.ps1:122` 之后；本轮未修改该脚本。

`verification/ctest-inventory.json`、`test-inventory-summary.json` 保存完整 268 个注册名，
不以该库存声称 268/268 PASS。执行 show-only 前将既有 Testing 目录完整复制到
`verification/ctest-testing-before/`，保留会被 CTest 临时日志更新的原始记录。

## 5. 历史失败索引与保护

`verification/historical-nonzero-records.json` 索引 FIX-247、TASK B 预检、M1 completion 和
desktop-preflight 范围内的小型 command/checkpoint/summary/execution/result JSON 及 JUnit。
共记录 126 个非零元数据字段和 12 份含 failure/error 的 JUnit；其中包含预期负控、
expected-exit 字段和备份重复，**不能相加当成 126 次产品失败**。索引记录原始路径、SHA、
JSON 字段和 argv。唯一无法解析的 XML 为历史 `release-gate-first-failure/unit-parser-only.xml`
（未定义实体 `&bad;`）；保留其原字节，列作未解析夹具，不猜测为新的执行结果。

去除审计副本重复后，FIX-247 的原始非零执行如下。路径以 `build/m1-fix-247/` 为基准，
各目录中的 `command.json`、stdout/stderr 均保留：

| 原始执行目录 | 退出码 | 性质 |
| --- | ---: | --- |
| `run-20261205T142749071281Z/baseline-original-repeat3` | 8 | 旧候选 repeat3：首轮通过、第二轮失败，不是三轮完成 |
| `run-20261205T142749071281Z/diagnosis-original-order` | 8 | 历史诊断失败 |
| `run-20261205T142749071281Z/diagnostic-invalid-case` | 2 | 预期参数拒绝负控 |
| `run-20261205T142749071281Z/diagnostic-wrong-mode` | 2 | 预期参数拒绝负控 |
| `run-20261205T142749071281Z/fixed-ja-kana-focus-loss` | 14 | 历史失焦失败 |
| `continuation-20261205T160817505155Z/repair-v2-build` | 1 | 历史编译失败 |
| `continuation-20261205T160817505155Z/focus-lifecycle-v2` | 14 | 历史失焦失败 |
| `continuation-20261205T160817505155Z/series-v3/focus-lifecycle-v3` | 14 | 历史失焦失败 |
| `continuation-20261205T160817505155Z/series-v4/focus-lifecycle-v4` | 14 | 历史失焦失败 |
| `continuation-20261205T183457765768Z/final-series/single-08-ja-romaji` | 14 | 当前候选未解决失败 |

旧 repeat3 的 Runtime SHA 是 `4e23af6ac695ce206d61d6b79c95d97837ed03164c644530b944701440875c2e`，
测试 EXE 是 `c2cf2a26387fa6938c83adefb1ee887765d0fd4a9ea6fe0da6f7ee728d5c9ff2`；均非当前值。
旧 M1 的 real_focus、release-gate/Helper File.Replace、预检第一轮断言等也通过上述通用索引
保留，不把原命令后续通过写成首轮从未失败。

本轮对 FIX-247 原始目录 **2,326 文件 / 2,716,016,286 字节**进行了前后逐文件 SHA 比对，
完全一致，见 `fix247-history-before.json`、`fix247-history-after.json`。
原始日志及本轮复制文件的 SHA 逐一吻合；未删除、改写原始失败或用修复前备份覆盖工作区。

## 6. 全部修改路径与 diff

开工为 11 个 tracked 修改、7 个 untracked；本轮仅更新以下三份原有未跟踪文档，
新增本报告，最终应为 11 个 tracked 修改、8 个 untracked。其余原有 15 文件不作修改。
完整最终路径、字节数、SHA 和副本见 `after/workspace.json`；tracked 与 index 完整补丁、
stat/numstat 及 untracked 副本均在 `after/`。本轮 diff 只涉及这四份报告，未更改生产或测试代码。

| 路径 | Git 类别 | TASK C 动作 |
| --- | --- | --- |
| `docs/adr/0006-adaptive-candidate-ranking.md` | tracked modified | 保留 |
| `docs/architecture/language-packages.md` | tracked modified | 保留 |
| `docs/architecture/overview.md` | tracked modified | 保留 |
| `docs/product/release-gate.md` | tracked modified | 保留 |
| `docs/product/requirements.md` | tracked modified | 保留 |
| `platforms/windows/tsf_edit/composition_writer.cc` | tracked modified | 保留 |
| `platforms/windows/tsf_product/product_test_seam.cc` | tracked modified | 保留 |
| `platforms/windows/tsf_product/product_test_seam.h` | tracked modified | 保留 |
| `tests/windows/tsf_edit/composition_tests.cc` | tracked modified | 保留 |
| `tests/windows/tsf_product/product_sink_tests.cc` | tracked modified | 保留 |
| `tools/product/verify_m1_desktop.ps1` | tracked modified | 保留 |
| `docs/product/local-gboard-roadmap.md` | untracked | 保留 |
| `docs/reports/LOCAL-GBOARD-FIRST-PRODUCT.md` | untracked | 更新当前状态，保留历史正文 |
| `docs/reports/LOCAL-GBOARD-HANDOFF.md` | untracked | 更新阻塞和恢复顺序 |
| `docs/reports/M1-DESKTOP-PREFLIGHT-FIX.md` | untracked | 保留 |
| `docs/reports/M1-FIX-247-FOCUS-RECOVERY.md` | untracked | 新增本报告 |
| `docs/testing/ai-selftest-contract.md` | untracked | 保留 |
| `docs/testing/product-acceptance-matrix.md` | untracked | 更新门槛和真实状态 |
| `tools/product/test_verify_m1_desktop.py` | untracked | 保留 |

开工 tracked diff 为 11 文件、985 插入、37 删除；本轮未触碰这些 tracked 文件。
build 下新增的核验脚本、命令记录、原始证据副本和索引均在当前证据根，不加入 Git。

## 7. 后续恢复条件与完整 M1 命令

负责人需先确认 TASK A 第 8 项失败的处理和续跑安排，取得同一冻结身份的 17/17 原始证据；
再执行同一候选的三轮完整 multilingual；随后按原注册运行 Binding Stress，核对 50 cycle
全部完成、真实绑定、宿主全文和资源释放。任何源码/测试/二进制/资源变化都须重新绑定证据。
这些步骤不在本轮自动补跑或修复，不能跨过失败，用其他场景 PASS 充数。

Binding Stress 的待执行命令如下，**本轮未执行**。执行前保存原默认 run-root 和 Testing
历史日志，确认没有并发产品构建，使用缓存内唯一 CTest 路径，不增加 timeout 参数：

```powershell
$repo = 'D:\EpoGO'
$build = Join-Path $repo 'build\m1-product'
$line = @(Get-Content -LiteralPath (Join-Path $build 'CMakeCache.txt') |
    Where-Object { $_.StartsWith('CMAKE_CTEST_COMMAND:INTERNAL=') })
if ($line.Count -ne 1) { throw 'Configured CTest must be unique.' }
$ctest = $line[0].Substring($line[0].IndexOf('=') + 1)
$evidence = Join-Path $repo ('build\fix247-binding-' + (Get-Date -Format 'yyyyMMddTHHmmss'))
$null = New-Item -ItemType Directory -Path $evidence -ErrorAction Stop
& $ctest --test-dir $build -C Release -R '^product\.integration\.sink_binding_stress$' `
    --no-tests=error --output-on-failure -V --output-log (Join-Path $evidence 'ctest.log') `
    --output-junit (Join-Path $evidence 'ctest.xml') *> (Join-Path $evidence 'console.log')
$code = $LASTEXITCODE
$code | Set-Content -LiteralPath (Join-Path $evidence 'exit-code.txt')
if ($code -ne 0) { throw "Binding Stress failed with exit $code; stop and preserve evidence." }
```

只有 TASK A、TASK B 和 Binding Stress 的同身份原始记录全部通过、报告一致，才可重新审定
`READY_FOR_FULL_M1_ACCEPTANCE`。该状态本身也不等于 M1 PASS 或 Public Beta PASS。

下一轮完整 M1 的既有正式命令如下，**本轮未执行，当前前置门槛仍阻断**：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "D:\EpoGO\tools\product\verify_m1_desktop.ps1" -RepoRoot "D:\EpoGO" -PythonExe "C:\Python314\python.exe"
```

需在负责人审定后的已解锁真实桌面前台执行，按原提示激活标题栏并点击 Start focus verification。
脚本先完整构建/运行 268 项，要求 verified 收据，再追加九次真实 Focus；不能加 PreflightOnly
后宣称全量完成。当前 dirty 候选不等于 clean commit，后续冻结/提交需单独明确授权。
MSI/EXE、对应源码包、签名和发布仍受既有门槛约束；真实安装、UAC、注册、宿主、生命周期
及 soak 仍未获授权。本轮没有 commit/push/merge/tag/PR，工作在此停止，等待负责人审定。

另留一项后续只读审查发现：`evidence_contract.ps1:229` 只从 `command[0]` 提取测试 EXE，
sink 的实际 EXE 位于 CMake 的 `-DEXE=` 参数，direct-sink DLL 也不在固定产品三 binary 集合中。
当前冻结记录已显式绑定二者；正式收据覆盖是否需补强留待下一阶段审定，本轮未扩范围修复。
Windows 普通 TSF DLL 的离线性是架构与依赖保证；Android 必须省略 INTERNET 权限才有平台约束，
当前没有 APK。没有改变学习、隐私、许可、离线或第三方源码约束。
