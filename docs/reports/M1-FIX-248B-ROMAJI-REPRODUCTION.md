# M1 FIX-248B — Japanese Romaji 单项隔离复现

本次结论：**`NOT_REPRODUCED`**。根因状态：**`ROOT_CAUSE_NOT_PROVEN`**。

2026-12-07 本地时间，本次依次执行 3 次 Japanese Romaji 单项，测试进程退出码全部为 0。每次都使用 FIX-248A 最终诊断 EXE、profile 4、固定输入 `nihon`、独立 run-root；发布的候选包含 `日本`，选择后的宿主全文严格等于 `日本`。本次没有复现历史菜单超时，也没有取得足以认定其根因的失败证据。三次诊断通过不代表修复完成或正式 M1 验收通过。

## 1. 环境、入口状态与旧证据保护

任务指定工作区为 `D:/EpoGO`，分支 `codex/windows-usable-m1`，HEAD `df2144af0218fa79f5fa68904bd0be77fd000590`。会话默认附带的桌面检出没有用于运行或修改。入口存在既有 dirty 修改；没有执行 Git 写操作。

实测环境：Windows 10.0.26300 x64，Windows PowerShell 5.1.26100.9818，Python 3.14.3，交互桌面 `WinSta0\Default`，Windows 会话 ID 1。证据时间使用 UTC；本地时间为 UTC+08:00。入口及三次运行前的进程探测均未发现活动的 `epocanva*.exe`、CTest、CMake、MSBuild、cl、link 进程。本次没有构建、安装工具、修改系统配置、注册或安装输入法。

本报告及 `build/m1-fix-248/248b/run-1` 至 `run-3` 在本次开始前已经存在。因此本次创建新的唯一批次：

```text
build/m1-fix-248/248b/reproduction-20261206T233635441720Z-7cd08bb0/
```

下文称其为 **本批次目录**。本次运行仅指这个目录内的 3 次运行，不与既有 248B 三次记录合并计数。旧报告已按字节保存为本批次 `prior-report.md`，32987 字节，SHA-256 `df75d80a0d40a4530b471e43170d49289d1b4c18c17486800e60841affb26784`。旧报告关于环境性根因的判断在本报告中作为待验证假设处理。

入口为 FIX-248A 与既有 FIX-248B 共 326 个证据文件建立逐文件保护清单，另对历史 Japanese Romaji 失败日志和现有 CTest 历史共 4 个文件保存摘要。交付检查结果由本批次 `delivery-verification.json`、`test-history-verification.json` 保存；逐文件完整路径和摘要由清单保存。未复用或覆盖旧 run-root。

## 2. 测试身份核对

Runtime 与 Repository 身份均调用现有 `tools/product/build_identity.ps1:Get-ProductSourceIdentity` 重新计算，身份子命令退出码 0；Runtime 范围为 607 个文件。二进制和资源均重新计算 SHA-256。

| 项目 | 本次入口及三次运行值 |
| --- | --- |
| 分支 | `codex/windows-usable-m1` |
| HEAD | `df2144af0218fa79f5fa68904bd0be77fd000590` |
| Runtime SHA-256 | `66268d34072686c8b3ee20c2a663a138e7c8dbd7d85d1b066a2ebe3aaa410f82` |
| Repository SHA-256，报告更新前 | `dcc38a423d1cf0bbadb34040d68ced74c093a7f83cc5b62895e5edb90a97512e` |
| 测试 EXE `build/m1-product/product/bin/epocanva_product_sink_tests.exe` | `e4feb7131a20703e6020c4701b8b5b4c523b90f0a0ba8017d52c1603d1fbf15d` |
| 正式产品 DLL `build/m1-product/product/bin/epocanva_tsf.dll` | `c012dba39827aae3859c8cd711a268c06120fa3a97271b5353da9a73c6afac35` |
| 实际测试加载的 direct-sink DLL `build/m1-product/product/bin/epocanva_tsf_direct_sink_test.dll` | `8e1717a021f9f45ad11944b8b225ec5d4fcb470b1926fb6768ac9720a21253e7` |
| Rime DLL `build/librime-english/rime/install/lib/rime.dll` | `fcd61cc5005517a6a57b893e9e73c8ca8ec38f08dd02ab5d41536ed8687437a9` |
| 词表 `build/product-data/epocanva_en_alpha.tsv` | `6e46587d8029d8c9cf17b20d33983d051caa6e5e70a3da6573707d25400aae6b` |
| 61 个语言资源文件的集合 SHA-256 | `f588f5574dad3028004fbb2b5b351f6c7152b8a22ac9159b820c577427221e9e` |

Runtime、EXE、正式产品 DLL、direct-sink DLL、Rime、词表和资源集合全部匹配 FIX-248A 最终交付记录。测试 EXE 与 FIX-248A `after/` 副本相同，与旧 EXE `63dbc8e5ccc3b6c8bdfa3aa57348dd98d59fcf70c1c56cee6d53c91598aff9cf` 不同。没有混用旧 EXE。每次运行前后，源码身份、二进制和资源摘要均未变化。

Repository 摘要包含文档，入口值与既有 248B `final-identity.json` 相同；它与 FIX-248A 交付时的 Repository 摘要不同，不将二者写成一致。本报告更新后的 Repository SHA 另存本批次 `delivery-identity.json`，不回写到报告，避免摘要自引用。Runtime 不包含本报告。

资源集合沿用 FIX-248A 范围和算法：递归枚举 `data/product`、`build/product-resources/product/data` 的文件，按 Windows Python `Path` 排序，对每行 `repository-relative-POSIX-path + TAB + file-SHA256 + LF` 的 UTF-8 字节求集合 SHA。逐文件结果保存在各次 identity JSON。所有语言资源是既有构建输入；本次只执行 Japanese Romaji 案例。

## 3. 单项入口与完整运行命令

已在运行前通过源码和二进制核实单项支持，没有用 `--help` 探测测试 EXE：

- `tests/windows/tsf_product/product_sink_tests.cc:5963` 解析单个 `--diagnostic-prediction-case` 参数；`:5980` 精确校验案例名和 `multilingual-prediction` 模式。
- `:3630` 将 `ja romaji` 定义为 profile **4**、输入 `nihon`、候选及最终全文 `日本`、预期 kind 5。
- `:3654` 在写设置、创建案例前跳过其他案例；`:3846` 单项结束直接返回，跳过额外场景。未使用 profile 7、8 或 9。
- 正式参数来自 `platforms/windows/product/CMakeLists.txt:809`，追加精确单项过滤；没有改候选预期或 timeout，也没有传入 `--watchdog-ms` 或焦点游离诊断参数。
- 本次 `support-check.json` 记录 EXE 含单项参数及 A–G 诊断字面量；静态 `dumpbin /nologo /exports` 退出码 0，确认 direct-sink DLL 含 `EpoCanvaTestQueryRomajiBinding` 导出。没有调用注册导出。

三次测试进程的完整命令如下，cwd 均为 `D:\EpoGO`。对应的精确 argv、时间、退出码和 SHA 也分别保存在 `run-N/command.json`，启动前参数另存 `invocation.json`。

```text
D:\EpoGO\build\m1-product\product\bin\epocanva_product_sink_tests.exe --product-dll D:\EpoGO\build\m1-product\product\bin\epocanva_tsf_direct_sink_test.dll --rime-dll D:\EpoGO\build\librime-english\rime\install\lib\rime.dll --data-dir D:\EpoGO\data\product --lexicon D:\EpoGO\build\product-data\epocanva_en_alpha.tsv --run-root D:\EpoGO\build\m1-fix-248\248b\reproduction-20261206T233635441720Z-7cd08bb0\run-1\host --mode multilingual-prediction --diagnostic-prediction-case "ja romaji"

D:\EpoGO\build\m1-product\product\bin\epocanva_product_sink_tests.exe --product-dll D:\EpoGO\build\m1-product\product\bin\epocanva_tsf_direct_sink_test.dll --rime-dll D:\EpoGO\build\librime-english\rime\install\lib\rime.dll --data-dir D:\EpoGO\data\product --lexicon D:\EpoGO\build\product-data\epocanva_en_alpha.tsv --run-root D:\EpoGO\build\m1-fix-248\248b\reproduction-20261206T233635441720Z-7cd08bb0\run-2\host --mode multilingual-prediction --diagnostic-prediction-case "ja romaji"

D:\EpoGO\build\m1-product\product\bin\epocanva_product_sink_tests.exe --product-dll D:\EpoGO\build\m1-product\product\bin\epocanva_tsf_direct_sink_test.dll --rime-dll D:\EpoGO\build\librime-english\rime\install\lib\rime.dll --data-dir D:\EpoGO\data\product --lexicon D:\EpoGO\build\product-data\epocanva_en_alpha.tsv --run-root D:\EpoGO\build\m1-fix-248\248b\reproduction-20261206T233635441720Z-7cd08bb0\run-3\host --mode multilingual-prediction --diagnostic-prediction-case "ja romaji"
```

执行顺序为第一次完成并确认通过后执行第二次，第二次确认通过后执行第三次。本批次每个叶目录在启动前都不存在；采集脚本拒绝复用目录，且拒绝在先前失败后继续运行。没有第 4 次测试。原有 `ReadyToType` 的焦点恢复照常运行，本次没有添加恢复动作或观察器。

## 4. 三次结果、候选及对象身份

下表时间均为 2026-12-06 UTC，即本地 2026-12-07 07:39–07:41。

| 运行 | UTC 起止 | 测试耗时 | 测试退出码 | 结果 | 实际候选 | 最终宿主全文 | readiness 恢复次数 |
| --- | --- | ---: | ---: | --- | --- | --- | ---: |
| 1 | 23:39:06.629761–23:39:12.572581 | 5.941393 s | 0 | DIAGNOSTIC PASS | 7 项，含 `日本` | `日本`，2 个 UTF-16 code units | 2 |
| 2 | 23:40:21.247620–23:40:27.959766 | 6.708644 s | 0 | DIAGNOSTIC PASS | 7 项，含 `日本` | `日本`，2 个 UTF-16 code units | 1 |
| 3 | 23:41:33.902673–23:41:40.752378 | 6.847947 s | 0 | DIAGNOSTIC PASS | 7 项，含 `日本` | `日本`，2 个 UTF-16 code units | 1 |

三次均输出完整的 `DIAGNOSTIC PASS (not formal acceptance)`，各有 16 条 `ok`、0 条 `FAIL`，stderr 均为 0 字节。该模式的成功退出路径见 `product_sink_tests.cc:6277`，不能改写成正式验收 PASS。

| 运行 | pid / STA thread | HWND，十六进制 | Document Manager canonical identity，十进制 | Context canonical identity，十进制 | binding context / generation |
| --- | --- | --- | --- | --- | --- |
| 1 | 57396 / 58508 | `0000000000171680` | 2605141399376 | 2605141399792 | 1 / 1 |
| 2 | 48344 / 53544 | `00000000003216C4` | 1465211295568 | 1465211295984 | 1 / 1 |
| 3 | 3064 / 44604 | `000000000089165A` | 2442403190608 | 2442403191024 | 1 / 1 |

每次候选首次满足当前 token 后和选择前稳定后各读取一次。三次共 6 次读取的内容相同：

```text
candidates=7 version=2 identity_status=0 context_id=1 generation=1 caret_utf16_code_units=5
[0] kind=0 text=nihon
[1] kind=5 text=日本
[2] kind=5 text=にほん
[3] kind=5 text=に本
[4] kind=5 text=2本
[5] kind=5 text=二本
[6] kind=5 text=ニホン
[synthetic-host] case=ja romaji profile=4 exact=1 utf16_code_units=2 verified_fixture_text=日本
```

三次各自的 Runtime、EXE、正式产品 DLL、实际 direct-sink DLL、Rime 和资源 SHA 均是第 2 节所列值；原始 `command.json` 每次独立记录完整值。

| 原始 stdout | 字节数 | SHA-256 |
| --- | ---: | --- |
| 本批次 `run-1/stdout.log` | 59424 | `4c8efc90aa437607764ae284c5c132aa1e7ac12b16adbb4d81e7f7ca89bba4c3` |
| 本批次 `run-2/stdout.log` | 51905 | `d2ae98e2a5425e2a7d903cf0601a0821fe196c365b3aad8d2516a17b8c7b867b` |
| 本批次 `run-3/stdout.log` | 53242 | `f54c39411b93e53b38a338bea3570468a15475be5e8ae3e8d8f2545fe6626584` |

## 5. A–G 阶段、HRESULT、binding counters 与宿主回读

每次有 11 个阶段采样：A、B、C、五个 D、E、F、G。完整字段和原始行号在 `summary-current-v2.json`，原始日志保持不变。时间为各次诊断 `elapsed_ms`，单位毫秒。

| 阶段 | run-1 | run-2 | run-3 | 三次共同状态 |
| --- | ---: | ---: | ---: | --- |
| A after BeginCase | 0 | 0 | 0 | 本案例 HWND、原始 DM、栈顶 Context 相符；engine 未就绪，bound=0，generation 不可用，宿主全文空 |
| B after ReadyToType | 4781 | 5515 | 5469 | bound=1，generation=1，初始候选快照 version=1，token 为 0 个 UTF-16 code units |
| C before input | 4796 | 5531 | 5484 | 与 B 相同 |
| D，五个字符完成后 | 4796–4843 | 5531–5578 | 5500–5547 | 逐字符全文及 selection 如下表；binding 不变 |
| E after input | 4843 | 5578 | 5562 | 宿主全文 `nihon`；5 个 UTF-16 code units；selection 双端均为偏移 5 |
| F before menu wait | 4859 | 5593 | 5578 | 宿主 revision=11，submitted revision=1，owed=1，尚为旧 token 快照 |
| G menu success | 4890 | 5609 | 5594 | revision/submitted=11/11，owed=0；token/input 均为 5 个 UTF-16 code units，version=2，7 项 |

B–G 共 30 个离散采样全部满足：`win32_focus_matches=1`、`dm_matches_original=1`、`context_matches_original=1`、`coordinator_bound=1`、`generation=1`、`target_losses=0`、`binding_invalidations=0`、`binding_last_loss_reason=0`、`observer_last_drop=0`、`rebind_pending=0`。`GetFocus`、DM `QI(IUnknown)`、`GetTop`、Context `QI(IUnknown)` 的 HRESULT 均为 0（S_OK）；`counters_status`、`binding_status`、`last_bind_status`、`last_target_revalidation` 也均为 0，但这些 status 字段不统称为 HRESULT。

| D 阶段字符完成数 | 实际宿主全文 | selection start/end，UTF-16 code-unit offset | host revision / submitted revision | matched / unexpected host edits |
| ---: | --- | --- | --- | --- |
| 1 | `n` | 1 / 1 | 3 / 1 | 1 / 0 |
| 2 | `ni` | 2 / 2 | 5 / 1 | 2 / 0 |
| 3 | `nih` | 3 / 3 | 7 / 1 | 3 / 0 |
| 4 | `niho` | 4 / 4 | 9 / 1 | 4 / 0 |
| 5 | `nihon` | 5 / 5 | 11 / 1 | 5 / 0 |

E 阶段的四条独立断言每次都通过：全文恰为 `nihon`、恰为 5 个 UTF-16 code units、selection 折叠、双端均为 UTF-16 code-unit offset 5 且 caret 在全文末尾。输入尝试/完成均为 5，产品 key-down=5、eaten=0，host-default=5 个 UTF-16 code units，suppressed=0。此证据来自完整 controlled TextStore，不是 token 缓存：读取及断言见 `product_sink_tests.cc:3403`、`:3544`，底层全文/selection getter 见 `tests/windows/tsf_edit/test_text_store.cc:1051`。

从 B 到 G，`works_accepted`、`coordinator_work_id`、`coordinator_candidate_snapshots`、`coordinator_engine_results_taken` 均由 1 变为 2；G 的 `last_submit_status=0`。旧 suggestion queue/submitted/completed 仍为 0。统一宿主路径不使用这些旧 suggestion 计数，不能据此宣称没有后端工作。

readiness 阶段另有 4 次直接观察到的焦点清空：run-1 第 19、31 行，run-2 第 19 行，run-3 第 19 行均为 `win32_focus=0`、`get_focus_hr=1`（S_FALSE）、`focused_dm_nonnull=0`，随后原有恢复输出 `set_focus_hr=0 verified=1`。对应 readiness 状态采样的 elapsed_ms 分别为 1610、4063、344、890；它们与 A–G 使用的时间起点不作原子对齐。四次均发生于 engine_ready=0、bound=0、尚无固定字符输入时；恢复后回到各自原始 DM/Context，之后正常绑定。本次未采集事件触发者或前台窗口归属，不能将其直接定为外部应用抢焦点。

## 6. 根因报告：九个问题

| # | 问题 | 本次证据及边界 |
| --- | --- | --- |
| 1 | Host 是否真正收到 nihon？ | **是，3/3。** 五个 D 前缀正确；E 的完整 backing store 为 `nihon`，5 个 UTF-16 code units，selection 为 5/5。原始 E 行分别为 run-1:53、run-2:41、run-3:43。 |
| 2 | 输入期间 Win32 Focus 是否改变？ | **C–G 采样未见改变。** 每次 HWND 与 Win32 focus 相同，且 thread/pid 属于本案例。readiness 有四次清空并恢复，均在输入前。离散采样不能排除间隔内短暂变化，也未识别清空焦点的触发者。 |
| 3 | TSF Document Manager 是否改变？ | **B–G 采样保持原 canonical identity。** readiness 焦点清空时没有 focused DM，恢复后仍是原对象；没有观察到输入阶段替换成另一个 DM。 |
| 4 | Context Stack 是否正确？ | **采样时栈顶正确。** `GetTop` S_OK，canonical identity 与原 Context 一致。仅核实栈顶，没有枚举栈深和下层 Context，不能扩写成全栈完整性证明。 |
| 5 | Coordinator 是否保持绑定？ | **B–G 保持，3/3。** bound=1、binding context=1、generation=1，loss/invalidations/drop/rebind 均为 0。A 尚未 ready 时 bound=0 是初始状态。 |
| 6 | 后端请求是否发生？ | **存在被接受的宿主观察工作，并取得对应新快照。** revision 11 已提交，work id/accepted 1→2，随后 token/caret 对应的 version 2 快照可读。`unified_host_input.cc:37` 构造并提交 `kObserveHostText`，`:59` 之后仅 Accepted 才记录 submitted revision。后端真实派发总数仍 unavailable；客户端创建计数及 results-taken 不是请求成功次数。 |
| 7 | Japanese Romaji 是否生成候选？ | **公开结果为是，3/3。** profile 4 的当前 `nihon` 快照含 `日本` 等六项 kind 5 转换，候选身份与绑定 generation/caret 一致。缺少 Decoder 原始候选列表及专用内部计数，不能给出其原始候选总数。 |
| 8 | Candidate Fusion 是否发布候选？ | **可直接证明融合链路之后的有效公开快照已到达协调器，3/3。** version 2、7 项可读且含 `日本`。源码中的 Fusion Merge/Publish 见 `engine/backend/backend_api.cc:1141`，有效协调器快照安装见 `platforms/windows/tsf_coordinator/backend_integration.cc:76`。缺少 Fusion 内部调用数和原始合并结果数，不将 snapshot 计数当成 Fusion 计数。 |
| 9 | 为什么菜单最终没有打开？ | **本次未发生该结果。** 三次均 `G-menu-success`，原等待决策与后续采样均 token/input=5、version=2、items=7，随后成功选择 `日本`。历史失败原因仍未证明，详见下文。 |

第 8 项的源码引用仅用于解释发布链路：Fusion Merge/Publish 在 `engine/backend/backend_api.cc:1141`；后端公开快照被适配器读取并过滤后进入 `platforms/windows/tsf_coordinator/backend_integration.cc:76`。本次没有补采 Fusion 内部日志。

`candidate_menu_open` 的严格含义是 seam 读取的 `candidate_snapshot.valid`（`platforms/windows/tsf_product/product_test_seam.cc:79`），不是实际 popup HWND 可见性的测量。UI 另有门控（`text_service_controller.cc:1288`）。本次确认的是原单项菜单等待契约、候选内容和最终文本成功；没有截图或独立窗口可见性证据。

计数解释：`coordinator_candidate_snapshots` 是安装有效协调器候选快照的累计次数（`backend_integration.cc:76`），不是候选条数或 Fusion 成功次数；`coordinator_engine_results_taken` 在结果获取不再 NotReady 时即可增加，失败和 retirement/discard 路径也可能增加（`coordinator.cc:1678`），不能独立证明特定后端成功。FIX-248A 在 `product_sink_tests.cc:3488` 明确将 `backend_dispatch_total`、`backend_result_total`、`backend_candidate_count`、`fusion_result_count` 输出为 **unavailable**，本报告保留该缺口。

### 历史失败的可证事实与未证假设

本次只读重开了历史 Japanese Romaji 原始日志及其 `command.json`，没有重新执行历史 EXE。日志仍为 `build/m1-fix-247/continuation-20261205T183457765768Z/final-series/single-08-ja-romaji/stdout.log`，SHA-256 `ab5e6c32dfcb1338f7aee5b5576252e2a48f1c3a5f2de32252b2829000f9d378`，原测试退出码 14。

历史日志第 23 行（1-based）直接记录 `open=0 items=0 token=0 input=0 expected_token=5 phase=0 bound=0 engine=1`。ready-success 时焦点、DM、栈顶 Context 正确；首次焦点为空的读数位于 EndCase 已恢复 `AssociateFocus` 之后。旧日志没有输入后的宿主全文、逐字符焦点、失败时 DM/Context、loss reason 或 backend/Fusion 证据。因此不能把清理后的焦点倒推为输入期间根因，也不能将 `token=0` 当成 Host 未收到 `nihon`。

已核对的代码说明一个**可能路径**：目标撤销时 `ProductTextController::OnTargetLost` 清宿主输入状态并关闭菜单（`text_service_controller.cc:1526`）；`ObservedBindingController::OnTargetLost` 在仍绑定时使绑定失效（`platforms/windows/tsf_coordinator/observed_binding.cc:29`）；未绑定时统一宿主工作路径提前返回。它与历史 `bound=0`、无菜单相容，但缺少失败现场的撤销原因，不能认定这就是当次完整因果链。`ContextDropReason` 的 ThreadFocusLost=14、ThreadFocusChanged=15（`platforms/windows/tsf_context/context_observer.h:71`），历史失败未保存相应读数。

本次输入前 4 次自然焦点清空说明桌面焦点状态确实会变化，却没有在 B–G 阶段触发失败。它们不能证明历史失败是环境问题，也不能排除产品或宿主其他撤销路径。**`engine_ready=1` 只证明引擎就绪，不能解释为完整输入链路正常。**

## 7. 实际命令、退出码与验证范围

以下是本次证据脚本的实际调用；脚本路径均在本批次 `scripts/`，不属于产品或测试源码。

```text
python -I D:/EpoGO/build/m1-fix-248/248b/reproduction-20261206T233635441720Z-7cd08bb0/scripts/capture_repeat.py entry
python -I D:/EpoGO/build/m1-fix-248/248b/reproduction-20261206T233635441720Z-7cd08bb0/scripts/capture_repeat.py run 1
python -I D:/EpoGO/build/m1-fix-248/248b/reproduction-20261206T233635441720Z-7cd08bb0/scripts/capture_repeat.py run 2
python -I D:/EpoGO/build/m1-fix-248/248b/reproduction-20261206T233635441720Z-7cd08bb0/scripts/capture_repeat.py run 3
```

| 操作 | 实际退出码或记录边界 | 证据 |
| --- | --- | --- |
| 入口 source identity | 0 | `entry-identity.json:identity_command` |
| 入口及三次运行前 PowerShell 进程探测 | 各 0，匹配数 0 | `entry-processes-command.json`、`run-N-processes-command.json` 及 stdout |
| 桌面、OS、PowerShell 环境探测 | 各 0 | `entry-desktop-command.json`、`entry-environment-command.json` |
| dumpbin 静态导出检查 | 0 | `support-check.json` |
| `capture_repeat.py entry` | 外层调用完成，未单独保存其进程退出码；上述身份/探测子命令有真实退出码 | `entry-summary.json` |
| `capture_repeat.py run 1` | 0；实际测试进程也是 0 | 后台完成通知；`run-1/exit-code.json`、`command.json` |
| `capture_repeat.py run 2` | 0；实际测试进程也是 0 | 同上，对应 run-2 |
| `capture_repeat.py run 3` | 0；实际测试进程也是 0 | 同上，对应 run-3 |
| `C:\Python314\python.exe -I D:\EpoGO\build\m1-fix-248\248b\reproduction-20261206T233635441720Z-7cd08bb0\scripts\summarize_repeat.py`，执行两次，只读分析 | 各 0 | `summarize-command.json`、`summarize-v2-command.json` |
| `capture_repeat.py verify`，同一绝对脚本路径，经 Python 子进程包装保存输出 | 以 `verify-command.json` 的实际值为准 | 报告写入后执行；`delivery-verification.json` |
| `git -C D:\EpoGO diff --check` | 以 `delivery-diff-check-command.json` 的实际值为准 | 报告写入后执行；不是测试 |

三次运行的 shell 工具在 20 秒后自动转为后台继续执行，未杀进程、未改变测试 timeout。上述测试耗时仅指测试子进程；外围还有文件摘要采集。原菜单等待、readiness 和内部 watchdog 参数均未修改。

本次采集/分析自身的错误及处理：

- 最早的宽范围文件定位调用工具超时，没有返回可引用的进程退出码；随后缩小为指定仓库。该调用没有启动测试。
- 第一次运行的 `command.json:stage_records` 因分析器未剥离行首缩进而为空，原始 stdout 包含全部 11 个阶段。修正只读解析后，最终汇总从三份原始 stdout 重新提取；没有覆盖原 command 或日志。
- 首版 `summary-current.json` 把全为数字的十六进制 HWND 字符串误转为十进制整数，并截短未加引号的案例名。保留首版，修正为保存原 HWND 字符串及完整 `ja romaji`，输出 `summary-current-v2.json`，以 v2 为准。两次分析退出码均为 0，均未运行测试。
- 一次内联只读分析在读取保护清单时使用默认 GBK 编码，退出码 1；改为显式 UTF-8 后清单读取成功，确认保护文件数 326。原始数据未变化。

没有执行完整 17 项、任何 CTest 测试、完整 M1、其他语言或额外焦点诊断场景；没有重建或签发正式产品验收 receipt。

## 8. 设计选择与文件清单

选择直接运行已核验的测试 EXE，复用正式 argv 并加精确单项过滤，以限定执行范围。放弃经完整 M1 或 CTest 包装器运行；它们不属于本次授权范围。保留原有 timeout 与预期，以便测得原契约的真实结果。

选择新的批次和 3 个独立 Host 根目录，保留原有失败目录、旧报告快照及旧 248B 证据。没有附加新的 GUI 或前台观察器，避免对本轮指定复现再增加观测条件；代价是本次未识别焦点清空的触发者。

修改的仓库文档仅有：

- `docs/reports/M1-FIX-248B-ROMAJI-REPRODUCTION.md`。该路径入口已存在，本次保留旧版后更新为当前批次报告，而非声称首次新增。

新增证据均在本批次目录，完整逐文件路径、字节数、SHA 见 `evidence-files.json`：

- `scripts/capture_repeat.py`、`scripts/summarize_repeat.py`。
- `prior-report.md`、`protected-evidence-before.json`、`source-files-before.json`、`test-history-before.json`。
- `entry-identity.json`、`entry-summary.json`、`entry-git.json`、`support-check.json`、`support-check-stdout.log`。
- 入口进程/桌面/环境的 `*-command.json`、`*-stdout.log`、`*-stderr.log`。
- `run-N-before-identity.json`、运行前进程探测的 command/stdout/stderr，N 分别为 1、2、3。
- 三个 `run-N/` 内各自的 `invocation.json`、`process.json`、`stdout.log`、`stderr.log`、`exit-code.json`、`command.json`、`run-N-after-identity.json`、`identity-verification.json`，以及 EXE 创建的完整 `host/`。
- `summary-current.json`、`summary-current-v2.json`，以及两次 summarize 的 command/stdout/stderr。
- `delivery-identity.json`、`delivery-git.json`、`delivery-verification.json`、`test-history-verification.json`、交付 diff-check 的 command/stdout/stderr。
- `evidence-files.json` 及其生成后写入的 `verify-command.json`、`verify-stdout.log`、`verify-stderr.log`；最后三个包装器文件不在该清单的生成时刻范围内。
- `tmp/` 为本批次 TEMP/TMP，供 PowerShell 类型探测临时文件使用，不计入证据清单。

产品源码、测试源码、测试预期、timeout、第三方目录及既有构建二进制均未修改；交付检查按入口逐文件清单核对，实际结论以 `delivery-verification.json` 为准。

## 9. 未完成事项、风险与下一步修复决策边界

本次完成的是授权的单项复现与证据采集。没有新的失败，因此不应将历史错误标为已修复，也不应合并不同 EXE 身份的验收结果。

仍缺少的证据：失败时的完整宿主文本和选区、当刻 HWND/DM/Context、独立绑定 generation 及撤销原因、焦点变化触发者、后端派发和 Decoder/Fusion 内部专用计数、真实 popup 可见性、Context 栈深及下层内容。对本次通过运行，全文、选区和 A–G 身份证据已齐；上述“失败时”证据只能在实际失败时取得。

下一步若要决定修复位置，优先在独立授权的范围内捕获一次失败的 B–G 轨迹及其撤销原因，再区分焦点、绑定、后端结果或发布/UI 门控。当前证据不足以选择修改 Japanese Decoder、Fusion、产品绑定策略或测试焦点维护中的哪一处；本轮均未修改。

本次只记录固定 controlled fixture 的输入/候选/宿主全文，这是任务明确要求的诊断范围；不采集真实用户输入、剪贴板或其他应用文本。对 AGENTS.md 第 2 节的原始文本日志禁令，本任务的固定测试夹具记录按任务书优先执行，并在此标明范围，不扩展到产品日志策略。本次没有调用联网工具或发起网络请求，也没有进行流量测量。Windows 普通 TSF DLL 的无网络保证是代码与依赖的架构约束；Android 可由省略 `android.permission.INTERNET` 形成平台约束。本次未改变这些保证或本地学习策略。
