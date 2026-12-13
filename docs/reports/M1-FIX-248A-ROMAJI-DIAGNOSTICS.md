# M1 FIX-248A — Japanese Romaji Host Input / Candidate Pipeline Diagnostics

状态：`ROMAJI_DIAGNOSTIC_BUILD_PASS`。根因：`ROOT_CAUSE_NOT_YET_PROVEN`。

本轮只完成代码审计、专用诊断补强、诊断版本构建和静态证据核验。没有执行新的 Japanese Romaji 测试；没有新的菜单成功、候选存在或最终文本为「日本」的运行证据。FIX-247 的 TASK A 仍为 7 PASS / 1 FAIL / 9 NOT_RUN，失败退出码仍为历史记录的 14。

## 1. 环境、工作区和检查点

执行工作区为任务指定的 `D:/EpoGO`，分支为 `codex/windows-usable-m1`，HEAD 为 `df2144af0218fa79f5fa68904bd0be77fd000590`。未使用启动会话所附的另一工作区。入口、本轮最终构建前、最终构建后的进程检查均未发现活动的 EpoCanva 测试、CTest、CMake、MSBuild、cl 或 link 进程；没有为清理进程而终止其他任务。

环境：Windows 10.0.26300 x64；Windows PowerShell 5.1.26100.9818；Python 3.14.3；CMake 3.31.6-msvc6；Visual Studio 17 2022 x64 / Release；构建日志中的 MSBuild 为 17.14.10。Windows SDK 为 10.0.26100.0。没有安装工具、修改系统配置、注册或安装输入法。

所有本轮证据均位于 `build/m1-fix-248/248a/`。源码身份使用现有 `tools/product/build_identity.ps1:Get-ProductSourceIdentity` 重新计算，未从历史报告复制数值。

| 检查点 | Runtime SHA-256 | Repository SHA-256 |
| --- | --- | --- |
| 本轮入口，源码尚未修改 | `3f7e17f29bdfa05bcf5e67fb01b82454104a0ff7b56775acfcdd52872b758cc5` | `d1804f5e4e9068394096938c52024f6983b5ecc09ae16852b9618056c2f1dd4d` |
| 首版 EXE 构建，尚无独立绑定 generation 接口 | `27309ca81e296a72e74e57fc624ff0d8b77b2c0aa8c99ed1015cb636aba516af` | `8d004566af8dd285e358e6fb2b502270c9491f8f1b7b0d4143e1b0144ff848e9` |
| 最终诊断源码，构建完成、本报告尚未创建 | `66268d34072686c8b3ee20c2a663a138e7c8dbd7d85d1b066a2ebe3aaa410f82` | `982aa1034fada6dbaafa7a3b4771d5cf46b8212e9b6478811ee27c817438e662` |
| 本报告创建后的交付检查点 | 见 `delivery-identity.json`，须与最终构建 Runtime 一致 | 见 `delivery-identity.json`；将本报告纳入后重新计算 |

入口、首版和最终版分别保存在 `entry-identity.json`、`post-build-identity.json`、`final-post-build-identity.json`。最终构建前后源码身份一致。完整仓库摘要包含本报告，因此报告不自嵌自身的交付摘要；交付摘要由独立 JSON 保存，防止循环变更。历史 TASK A 的 Repository `830ffa…`、TASK C 后的 `d1804…` 与本轮修改后的摘要不得互换。

本地 `origin/codex/windows-usable-m1` 与 HEAD 均指向预期提交。所有基线 diff 均以该提交为基准；没有联网查询服务器最新引用，也未 fetch。入口已有 11 个 tracked 修改路径和 8 个 untracked 路径，均已纳入入口清单。本轮保留原有修改。

## 2. 实际修改和完整 diff

本轮源码与报告变更仅有以下四个路径：

1. `tests/windows/tsf_product/product_sink_tests.cc`：增加只在 profile 4、案例名 `ja romaji`、固定输入 `nihon`、无预置宿主文本时启用的诊断类、专用逐字符输入观察、宿主回读断言及 A–G 阶段钩子。
2. `platforms/windows/tsf_product/product_test_seam.h`：新增独立的 `EpoCanvaTestRomajiBinding` 值结构及只读导出声明；原 `EpoCanvaTestCounters` 布局不变。
3. `platforms/windows/tsf_product/product_test_seam.cc`：实现 `EpoCanvaTestQueryRomajiBinding`，只复制现有 `controller->Snapshot().coordinator`，读取当前绑定 identity、work identity 和既有计数。
4. `docs/reports/M1-FIX-248A-ROMAJI-DIAGNOSTICS.md`：本报告。

后两项 seam 源文件属于任务允许的必要诊断辅助代码。现有导出只能返回候选快照的 generation，无法满足独立记录当前绑定 generation 的要求；没有用 `target_binds`、宿主的固定 generation 或候选 generation 代替。CMake 的 `platforms/windows/product/CMakeLists.txt:137`、`:188`、`:212` 表明 seam 只编入不分发的 direct-sink 测试 DLL，不编入正式产品 DLL。没有修改 Product Controller、Observer、Coordinator、Japanese Decoder、Rime 上游、CTest 注册、timeout 或候选/最终文本预期。

以下公共测试辅助函数与本轮入口保持字节一致：`SendTextHost`、`SendTextAdaptive`、`ReadyToType`、`WaitForMenuForToken`、`BeginCase`、`EndCase`。`tests/windows/tsf_edit/test_host.cc` 与 `.h` 未修改。交付脚本记录各函数摘要和逐项一致性检查。

差异证据：

- `entry-complete-tracked.diff`：入口所有 tracked dirty 变更的完整 diff，逐段审计，包括既有文档、composition writer、seam、product sink 和 desktop preflight 修改。不能把它全部归为本轮工作。
- `entry-fix247-test-focus.diff`：入口 FIX-247 测试/焦点相关路径的完整 diff；两个 `test_host` 文件没有本地 diff。
- `entry-dirty-files.json`：入口 19 个 dirty/untracked 文件的字节摘要。
- `fix248a-complete.diff`：本轮三个源码文件相对入口快照的完整增量，加上本报告全文的新文件 diff。
- `final-complete-tracked.diff`：交付时相对 HEAD 的全部 tracked diff，包含既有修改。
- `before/`：入口 sink 源文件、两个 seam 源文件、旧 EXE/PDB（PDB 存在时）及旧 direct-sink DLL。
- `initial-build/`：保留首版中间 EXE，避免与最终版 SHA 混用。
- `after/`：交付源码快照、最终 EXE、最终 direct-sink DLL。
- `evidence-files.json`：证据文件逐路径、字节数和 SHA-256 清单；不对清单本身做自引用摘要。

## 3. 审计结论和诊断设计

### 3.1 原始失败能证明什么

已直接读取历史原始日志 `build/m1-fix-247/continuation-20261205T183457765768Z/final-series/single-08-ja-romaji/stdout.log`。SHA-256 为 `ab5e6c32dfcb1338f7aee5b5576252e2a48f1c3a5f2de32252b2829000f9d378`，与任务说明一致。原日志及 TASK A 的 189 个证据文件保留原位，并逐文件复核。

原日志在 `ready-success` 时记录 HWND 和 TSF canonical identity 正确，`engine_ready=1`、`bound=1`、`observer_published=1`；接着只记录 `text stays with the host`，再在菜单超时处出现 `bound=0`、两个 token 的 UTF-16 code-unit 数均为 0。输入后没有宿主全文和 selection 回读，也没有逐字符焦点/绑定快照。

清理阶段第一次发现 Win32 focus 为空和 TSF `GetFocus=S_FALSE` 的日志位于 `EndCase` 已执行恢复 `AssociateFocus` 之后。该读数不能倒推输入期间或菜单等待期间的焦点，也不能据此把根因直接定为 B 或 C。

### 3.2 输入、宿主全文和单位

入口 `SendTextHost` 调用 `SendTextAdaptive`，后者逐字符调用 `SendCharAdaptive`。`SendVirtualKeyAdaptive` 实际调用两次 `OnTestKeyDown`、一次 `OnKeyDown` 和一次 `OnKeyUp`；未吞键时，`ApplyHostDefault` 通过 `RunExternalEdit` 实施宿主默认编辑。`SendTextHost=true` 表示这些检查通过并且没有成功路由的按键被产品吞掉；它没有核对编辑后的整个 backing store 与预期全文相同。

专用 `SendFixedTextHost` 保持上述逐字符路由、失败传播和全部输入后的 ownership 检查，只在各字符完成后插入观察。没有插入 `PumpSlice`、新的 readiness wait、focus repair 或额外文本编辑。`input_events_attempted/completed` 按一次固定字符输入路由计数，不声称是操作系统物理按键事件数；同时记录产品 `key_downs/eaten` 和 route 自身的 UTF-16 code-unit 计数。

输入后直接调用 `TestDocument::text_utf16()`，读取整个 controlled backing store，而非 token 缓存或候选输入。`test_host.h:146` 和 `test_text_store.cc:1051` 的实现是直接复制/读取 store 值，不申请 TSF 锁、不改变 selection、不运行消息循环。未采用额外同步 TSF read session：`test_text_store.cc:223` 的锁授予路径可以清除既有 pending async 状态，可能改变被诊断的执行顺序。

E 阶段之后、F 阶段之前新增四条会真实失败的断言：

- 宿主全文严格等于 `L"nihon"`；逐 UTF-16 code unit 的全文相等同时证明没有重复或丢失字符。
- 宿主全文恰为 5 个 UTF-16 code units。
- `selection_start_utf16 == selection_end_utf16`，选区为空。
- 两个 selection endpoint 均为 UTF-16 code-unit offset 5，且全文大小也为 5，证明 caret 在全文末尾。

非折叠选区的 active end 没有直接只读 accessor，因此 trace 中 caret 为 -1、`caret_available=0`；不从非空选区猜测 caret。只读取本案例拥有的 `TestDocument`，不会根据当前焦点去读取其他文档内容。

### 3.3 A–G 阶段

代码入口位于 `product_sink_tests.cc:3363`，调用点位于 `:3691` 起。所有阶段输出以 `[romaji-stage]` 为前缀，包含相同字段集。

| 阶段 | 钩子 | 说明 |
| --- | --- | --- |
| A | `A-after-BeginCase` | `BeginCase` 成功后，保存本案例原始 Document Manager/Context canonical identity 并观察激活后的状态。 |
| B | `B-after-ReadyToType-success` | readiness 返回后立即观察；失败则输出对应 failure 标签，不伪装成功。 |
| C | `C-before-SendTextHost` | 专用固定输入路径开始前观察。 |
| D | `D-after-character` | 固定输入的每个字符完成后观察，共五次；若失败则输出 `D-character-failed` 并保留已完成的计数。 |
| E | `E-after-SendTextHost` | 输入函数返回后观察，随后独立执行全文、UTF-16 code-unit 数、selection 和 caret 断言。 |
| F | `F-before-WaitForMenuForToken` | 原有菜单等待开始前观察。 |
| G | `G-menu-success` / `G-menu-timeout` | 原有等待函数返回后立即观察；同时附带该函数最后一次菜单决策使用的 `wait_decision_*` 值。 |

原菜单等待的 15000 ms、readiness budget、menu 稳定等待和预期 `日本` 保持原值。G 阶段没有在等待函数内部插入新泵或额外轮询，最后决策值与随后的新快照分别记录，不把它们伪称为原子快照。新旧日志均不能证明两个采样点之间没有短暂状态变化；诊断输出本身也会增加少量耗时。

每阶段字段包括：

- Win32：本案例 HWND、`IsWindow`、本线程 `GetFocus`、本案例 HWND 及 focus HWND 的进程/线程 ID、是否匹配本案例窗口。
- TSF：`ITfThreadMgr::GetFocus` HRESULT、Document Manager 非空标记、`QI(IID_IUnknown)` HRESULT 和 identity、保存的原始 manager identity、`GetTop` HRESULT、Context canonical identity 和原始 context identity。临时返回和 QI 引用均在单次采样内释放；原始对象由 Case/TestHost 持有。接口声明已核对本机 SDK `msctf.h:1090`、`:2081`、`WinUser.h:5913`、`:10275`；canonical 比较方式与 `context_observer.cc:107` 一致。
- 产品：`engine_ready`、`coordinator_bound/phase`、独立绑定 `generation`、observer context/published/awaiting_bind、gate、permission、last_bind_status、last_target_revalidation，以及 target loss、binding invalidation、observer drop、rebind 状态。
- 候选/任务：host token 与 candidate input 的 UTF-16 code-unit 数、menu flag、items、version、独立 candidate generation/context/caret、legacy queue/suggestion pending/in-flight、host_context owed/in-flight/revisions/caret、work kind/outcome/id/generation、candidate snapshot 数及 coordinator engine-results-taken 数。
- 宿主：实际全文的 UTF-16 code-unit 数、固定字母表的转义表示、selection 两端、折叠 caret、输入路由尝试/完成数、吞键数、产品 key-down/eaten 计数、route 的 typed/host-default/suppressed UTF-16 code-unit 数。

只允许本案例固定 `nihon` 字母表的受控文本以 `\uNNNN` 表示；其他字符及超过 64 个 UTF-16 code units 的异常内容均遮蔽，仅保留大小/不相等标记。不会记录真实用户输入历史、其他应用文本、窗口标题或真实字段名称。

### 3.4 只读诊断接口和计数含义

`EpoCanvaTestQueryRomajiBinding` 返回 0 表示读取成功，1 表示输出指针为空，2 表示本 STA 没有测试控制器；非空输出先归零。它不调用 Bind/Pump/SetFocus/Submit，不修改现有结构，不建立新的产品对象。`generation_available` 要求调用成功且 `bound != 0`；candidate generation 另由原有 `EpoCanvaTestCandidateIdentity` 返回，并使用其单独 status 标记有效性。无绑定时的零/default 或残留 identity 值不被解释为有效当前绑定。

已有 `engine_requests/results` 来自 `ClientProvider` 的客户端创建请求/结果，不是每个输入的后端请求，因此日志明确命名为 `client_create_requests/results`。`suggestion_submitted/completed` 是旧 suggestion 工作的接受/归闲计数，完成不等于生成了候选。`unified_host_input.cc:21`、`:58` 的统一路径直接调用 `SubmitBackendWork`，可能完全不经过这些旧计数。`queue_pending/in_flight` 也不能当成整个 executor 的队列深度。

新增接口读取的 `work_id`、`work_generation`、`candidate_snapshots`、`engine_results_taken` 均沿用 `CoordinatorSnapshot` 原语义，不伪造后端/Fusion 专属归因。实际 backend dispatch 总数、backend 原始候选数和 Fusion 结果数没有现有可读快照字段；日志明确写 `unavailable`。没有为了填这些字段而修改禁止修改的产品路径。

`candidate_menu_open` 对应 seam 中 `candidate_snapshot.valid`，不是外部已安装应用中可见候选窗口的证明。本测试仍是 controlled TextStore + direct sink，不能改称已安装 TSF 宿主验收。

## 4. 构建、二进制和资源身份

旧 EXE 与旧 direct-sink DLL 分别保存在 `before/epocanva_product_sink_tests.exe`、`before/epocanva_tsf_direct_sink_test.dll`，逐字节 SHA 复核一致。首版中间 EXE 另存 `initial-build/`。最终交付使用下面的最终版 SHA，不使用首版 EXE SHA。

| 文件/集合 | 本轮入口 SHA-256 | 最终构建 SHA-256 |
| --- | --- | --- |
| `build/m1-product/product/bin/epocanva_product_sink_tests.exe` | `63dbc8e5ccc3b6c8bdfa3aa57348dd98d59fcf70c1c56cee6d53c91598aff9cf` | `e4feb7131a20703e6020c4701b8b5b4c523b90f0a0ba8017d52c1603d1fbf15d` |
| 正式 `epocanva_tsf.dll` | `c012dba39827aae3859c8cd711a268c06120fa3a97271b5353da9a73c6afac35` | 相同 |
| 受控 `epocanva_tsf_direct_sink_test.dll` | `975ba8aa5790eb20ed7b76e116e1a0488adeb9cbae76dee6def55b8b125ded1d` | `8e1717a021f9f45ad11944b8b225ec5d4fcb470b1926fb6768ac9720a21253e7` |
| `build/librime-english/rime/install/lib/rime.dll` | `fcd61cc5005517a6a57b893e9e73c8ca8ec38f08dd02ab5d41536ed8687437a9` | 相同 |
| `build/product-data/epocanva_en_alpha.tsv` | `6e46587d8029d8c9cf17b20d33983d051caa6e5e70a3da6573707d25400aae6b` | 相同 |
| 61 个语言资源文件的集合摘要 | `f588f5574dad3028004fbb2b5b351f6c7152b8a22ac9159b820c577427221e9e` | 相同 |

资源集合沿用 FIX-247 实际生产函数的范围和排序：递归包含 `data/product` 与 `build/product-resources/product/data` 下的文件，按 Windows Python `Path` 排序，对 `repository-relative-POSIX-path + TAB + file-SHA + LF` 的 UTF-8 字节求 SHA-256；英文 TSV 单列。逐文件 SHA 和字节数在各 identity JSON。正式产品 DLL 没有意外变化；测试 DLL 因新增只读导出而预期变化，不能声称其字节与旧失败运行相同。

未重新 configure 或签发产品 receipt；已有 CMake cache 的构建标识仍为历史 `df2144af…+dirty.3f7e17f29bdf`。这保留了正式产品 DLL 的既有身份。最终诊断源码身份由独立 SHA 绑定，不能把旧嵌入标识当作本轮完整源码身份，也不能据此宣布新的正式 M1 候选。

## 5. 实际命令、退出码和验证范围

精确绝对工具路径、参数、cwd、构建临时目录和 UTC 起止时间在 `build-command.json` 与 `final-build-command.json`。两次均只指定 `epocanva_product_sink_tests` 目标，没有构建 ALL 或运行 CTest。

```powershell
# 两次命令中的 $cmake 均为现有 CMakeCache.txt 指定并已验证存在的 cmake.exe。
# 真实展开后的 argv[0] 保存在对应 command.json。
& $cmake --build D:/EpoGO/build/m1-product --config Release --target epocanva_product_sink_tests --parallel 8 -- /p:BuildProjectReferences=false /nr:false
# exit 0：首版，仅编译测试 EXE；未运行测试。

& $cmake --build D:/EpoGO/build/m1-product --config Release --target epocanva_product_sink_tests --parallel 8 -- /nr:false
# exit 0：最终版，包含既有依赖遍历和 direct-sink 诊断 DLL 的必要重新链接。
```

第二次构建日志会列出依赖库、正式产品目标和 deployment test EXE 的构建节点，并在 build 树内暂存 deployment 数据。这是 CMake 已有 `add_dependencies` 的行为；没有启动那些测试 EXE。实际重新编译记录为 `text_service.cc`（测试变体包含新增头）、`product_test_seam.cc` 和 `product_sink_tests.cc`。正式产品 DLL 的前后摘要一致。

本轮证据生产/核验命令：

| 命令 | 实际退出码 | 证据 |
| --- | --- | --- |
| `powershell.exe -NoProfile -ExecutionPolicy Bypass -File D:/EpoGO/build/m1-fix-248/248a/capture-entry.ps1` | 0 | 入口状态、原始证据清单、完整 dirty diff；related_processes=0 |
| `python --version` | 0 | Python 3.14.3 |
| `. D:/EpoGO/tools/product/build_identity.ps1; Get-ProductSourceIdentity -RepoRoot D:/EpoGO`，经 PowerShell 执行 | 0 | `entry-source-identity.json` 及所有后续检查点 |
| `python -I D:/EpoGO/build/m1-fix-248/248a/capture.py snapshot entry --preserve-old-exe` | 0 | 入口二进制/资源 SHA、旧 EXE/PDB |
| `python -I D:/EpoGO/build/m1-fix-248/248a/capture.py build` | 0 | 首版构建，`build-result.json` |
| `python -I D:/EpoGO/build/m1-fix-248/248a/protect-auxiliary.py` | 0 | seam 源码、旧测试 DLL 和中间 EXE 备份 |
| `python -I D:/EpoGO/build/m1-fix-248/248a/build-final.py` | 0 | 最终构建，`final-build-result.json` |
| `python -I D:/EpoGO/build/m1-fix-248/248a/finalize.py` | 见 `verification-result.json` 和 `finalize-command.json` | 报告后身份、源码范围/公共辅助函数/原证据保护、diff、导出表和交付副本 |

静态核验的实际命令参数和退出码在 `verification-commands.json`：`git diff --check`、`git diff --exit-code -- tests/windows/tsf_edit/test_host.cc tests/windows/tsf_edit/test_host.h`、状态/文件枚举/完整 diff，以及对旧测试 DLL、新测试 DLL、正式产品 DLL 的 `dumpbin /nologo /exports`。导出表解析不会加载 DLL 或激活 TIP。新诊断导出只应出现在新测试 DLL，正式产品 DLL 与旧测试 DLL均不含该导出。

探索时遇到并处理的工具/路径错误也保留结论：

- 第一次 PowerShell 进程过滤表达式把 `D:\EpoGO` 用作正则，退出 1，原因是 `\E` 无效转义；改用字符串 `Contains`，后续检查成功。
- `Get-Command cmake,git,powershell` 探针退出 1，`cmake` 不在该 PowerShell PATH；随后使用已存在的 cache 指定工具，`cmake --version` 退出 0。没有安装或改 PATH。
- 一次 `rg` 使用了不存在的 `product_controller.*` 及按目录猜测的 CMakeLists 路径，退出 2；随后核对实际 `text_service_controller.*` 和 `platforms/windows/product/CMakeLists.txt`。
- 一次查找生成 tlog 的 `rg` 退出 2，该推测路径不存在；源文件中的 `#ifdef EPOCANVA_TSF_DIRECT_SINK_TEST`、实际构建和静态导出检查提供所需证据。
- 入口与增量的 `git diff --no-index --numstat` 属差异显示命令，不作为测试通过证据；未把其复合 shell 最终退出状态当作逐子命令退出码。

两次构建均成功，无新的测试退出码。Japanese Romaji、17 用例、Binding Stress、正式 M1 和完整 CTest 均未执行；没有安装/注册输入法，没有 commit、push、merge、tag 或 PR。

## 6. 失败分类和未解决问题

本轮最终分类为 `ROOT_CAUSE_NOT_YET_PROVEN`，不把原超时的 `bound=0` 直接升级为 D，更不据此宣称 Decoder 或 Fusion 失败。分类所需证据如下，供后续获准的单例运行分析：

| 类别 | 所需证据及当前缺口 |
| --- | --- |
| A. Host 未收到完整 nihon | E 阶段全文/大小/selection 断言及 D 阶段前缀观测。旧日志缺少回读；新代码尚未执行。 |
| B. Host 正确但 Win32 Focus 丢失 | 必须先有全文 `nihon` 的证据，再在输入/等待阶段观察本案例 HWND 失焦；清理后的焦点不能替代。 |
| C. Win32 正确但 TSF Document Manager 改变或为空 | Win32 HWND 同时正确，`GetFocus` HRESULT/null/canonical identity 和 top context 证明偏离原始 manager/context。 |
| D. TSF manager 正确但 Observer/Coordinator 解绑 | 同阶段 canonical manager/context 正确，而 observer/bound/drop/revalidation 状态证明解绑；不能只看 timeout 的 bound。 |
| E. 仍绑定但没有后端请求 | 结合 host_context owed/submitted revision、work kind/id/generation、work outcome；仅 legacy queue 或 suggestion 为零不构成证明，离散快照也可能漏掉瞬时派发。 |
| F. 请求已发送但没有候选 | 需要可归因于 profile 4/当前 binding/work 的后端返回证据。通用 `engine_results_taken` 不能单独证明具体后端返回及候选数。 |
| G. 候选已生成但 Fusion/发布失败 | 需要原始后端候选与 Fusion/发布链证据。当前允许的只读快照没有这些专属计数，明确记录 unavailable。 |
| H. 菜单存在但 token/version 不一致 | 对比 G 的原等待决策值、新快照 token UTF-16 code-unit 数/version、候选 identity/generation 和独立当前绑定 identity/generation；必要时关联连续快照，不能把两个非原子采样当成同一次版本。 |

这些诊断补强可更精确地区分 A–D，并保留 E/H 分析所需的现有工作状态。它们没有补造 F/G 的内部后端归因。未经新运行，不能确定首次偏离发生在哪个字符、哪个消息泵或哪次 revalidation。

## 7. 后续阶段前的限制

`ROMAJI_DIAGNOSTIC_BUILD_PASS` 只表示诊断代码可构建、最终 EXE/测试 DLL 有独立 SHA、正式产品 DLL/Rime/语言资源保持原身份，以及本轮静态证据保护检查成立。它不代表 Japanese Romaji 修复、单例运行通过、所有阶段输出已在运行时验证或真实安装宿主已验收。

下一阶段若获准执行，必须使用新的独立运行目录和本报告最终 EXE/诊断 DLL SHA，重新保存同一检查点的源码/资源身份，不能覆盖 FIX-247 原始失败或复用本轮构建日志作为运行日志。F/G 若仍缺证据，继续保留 `ROOT_CAUSE_NOT_YET_PROVEN`，再提出有明确范围的诊断请求；本轮不修改禁止修改的产品路径。
