# First complete product — Windows M1 closure

## 当前核对：FIX-248C，2026-12-07

当前结论：**ROMAJI_FIX_BLOCKED**，根因状态 **ROOT_CAUSE_NOT_PROVEN**。
[FIX-248C 报告](M1-FIX-248C-ROMAJI-REPAIR.md) 已复核 FIX-248A、最新 FIX-248B、
历史失败原始日志、现有 diff 和实际候选身份。最新 FIX-248B 的实际结论为
`NOT_REPRODUCED`：三个独立 Japanese Romaji 单项均退出 0，不能据此宣称历史失败已修复。

FIX-247 原 Japanese Romaji 菜单超时及退出 **14** 保留。旧日志只证明 ready 后发生解绑并且
菜单未满足当前 token 条件，缺少失败时的全文、选区、HWND/DM/Context 和撤销原因。
清理 `AssociateFocus` 后的失焦不能倒推为输入期根因。较早 FIX-248B 报告也没有关闭根因。

当前使用 `D:/EpoGO`，分支 `codex/windows-usable-m1`，HEAD
`df2144af0218fa79f5fa68904bd0be77fd000590`，运行时源码身份为
`df2144af0218fa79f5fa68904bd0be77fd000590+dirty.66268d340726`，与最新 FIX-248B 交付一致。
正式产品 DLL、实际测试加载的 direct-sink DLL、测试 EXE、Rime 和 61 项资源摘要均已重新核对。
旧 `.3f7e17f29bdf` 是下方 FIX-247 的历史身份，不代替当前诊断源码身份。
文档更新后的 Repository SHA 单独记录在本轮 `delivery-identity.json`，不嵌入报告自身。

| 证据 | 本次复核结果及边界 |
| --- | --- |
| FIX-248A | `ROMAJI_DIAGNOSTIC_BUILD_PASS`；诊断构建，不是故障修复 |
| 最新 FIX-248B 的三次独立运行 | 退出 0/0/0；完整 `nihon`、UTF-16 code-unit offset 5 的折叠选区、当前候选 `日本` 和选择后全文 `日本`；属于既有诊断证据 |
| FIX-248C 产品/测试源码修改 | 无；没有可由现有证据确定的最小修复层 |
| FIX-248C 修复后三次定向回归 | 全部 `NOT_RUN`，退出码为空；未产生修复候选 |
| 正式 M1、三轮 multilingual、Binding Stress | 本轮未运行；既有前置阻塞继续保留 |

候选菜单标记来自 seam 的 `candidate_snapshot.valid`；当前证据未独立测量真实 popup 的可见性，
也没有 backend dispatch、Decoder 原始候选数或 Fusion 内部专属计数。
本轮只新增 FIX-248C 报告并更新本文件与交接文件，没有构建、签发产品收据或覆盖旧运行成绩。
证据根为 `build/m1-fix-248/248c/review-20261206T235813067561Z-ccade5e4/`。

以下保留 FIX-247 及更早报告，身份与成绩只归属于对应历史检查点。

## 2026-12-06 历史核对：FIX-247 TASK C

当前结论：**BLOCKED_TASK_A_AND_TASK_B_PREREQUISITES**。原始命令核验得到 TASK A
**7 PASS / 1 FAIL / 9 NOT_RUN**；第 8 项 Japanese Romaji 的实际退出码为 **14**。
TASK B 预检实际退出 **3**，三轮完整 multilingual 均为 NOT_RUN、无测试退出码。
因此本轮没有启动 Binding Stress、完整 268 项 M1 或正式收据生产；不能标记
`READY_FOR_FULL_M1_ACCEPTANCE`，也没有 M1 PASS 或 Public Beta PASS。

已通过的双失焦诊断（启动期恢复、已绑定后恢复、旧候选/version/generation 拒绝，退出 0）
和 7 项独立语言诊断分别保留，不能替代其余 10 项的执行或 TASK B。
当前候选仍是 `df2144af0218fa79f5fa68904bd0be77fd000590+dirty.3f7e17f29bdf`，
Runtime SHA 与失败检查点一致。本轮报告更新会改变 Repository SHA；最终值单独保存在
Git 忽略的证据目录，不能把旧 Repository SHA 声称为文档更新后的身份。

完整身份、逐项原始证据、历史失败索引、Python 预检、正式测试定义及恢复条件见
[M1-FIX-247-FOCUS-RECOVERY.md](M1-FIX-247-FOCUS-RECOVERY.md)。
证据根为 `build/fix247-task-c-20261206/`。MSI/EXE 仍未完成，真实安装验收仍未获授权。
原来的完整产品报告保留如下，仅代表 2026-12-05 的历史候选和运行，不归入 FIX-247 新成绩。

## 2026-12-05 历史结论

结论：**PARTIAL**。当时仅处理任务 A–E 的 Windows M1 收口，未将 Windows 内部版本称为
完整 Local Gboard 或 Public Beta。当时修复后产品全量 268 项全部执行，267 通过、1 失败、
0 跳过；唯一失败是后台无法取得真实前台的 real_focus。没有签发 verified 产品收据。

## Environment and source reconciliation

Windows 11 Pro x64 build 26300，普通用户；现有 VS 2022 / MSVC、SDK 10.0.26100.0、
CMake 3.31.6-msvc6、Python 3.14.3。版本探测退出 0，原始记录为 `environment.json`。
项目输出均在 build 下；没有安装工具、提权或修改系统配置。默认 PATH 未列出 cmake/ctest，
使用既有 CMakeCache 与正式 producer 发现的已安装工具；精确路径在 build 命令记录中。

| 身份 | 当前核对值 |
| --- | --- |
| 原工作区 / 分支 | OneDrive 下 EpoCanva / feat/internal-acceptance-round |
| 原 HEAD | 3401bf40c8701032fcf08cb8b886f2d17b50a71e |
| origin/main | 5c0f11b1fa94c965e1a00f920272860c2d20ff73 |
| fetch 后 origin/codex/windows-usable-m1 | df2144af0218fa79f5fa68904bd0be77fd000590 |
| 使用的现有工作区 / 分支 / HEAD | D:/EpoGO / codex/windows-usable-m1 / df2144af0218fa79f5fa68904bd0be77fd000590 |
| 原 HEAD 相对 M1 | 0 个独有提交，落后 14 个提交 |

执行了任务指定的 status、rev-parse、branch、worktree、100 条 log、diff check/stat、remote、fetch
和远端 SHA/左右提交比较。fetch 退出 0；22 条补充核对命令逐项记录且退出 0。
未 stash、reset、clean、切换覆盖、cherry-pick、commit、push、tag、merge 或创建 PR。

原工作区备份：`build/reconciliation/20261205-130816/`，含 binary tracked diff、index diff、
5 个 untracked 副本及逐文件 SHA-256/字节数。原文件保持原样。逐项结论：

| 原文件 | 比较结果 |
| --- | --- |
| CMakeLists.txt | Root 增加 backend_session 注册尚未迁入；Backend 已有真实注册，本轮不重复增加库存 |
| platforms/windows/tsf_edit/composition_writer.cc | 右侧 token 保护确实未进入 M1；本轮先重现再迁入 |
| tests/windows/tsf_edit/composition_tests.cc | 四个右侧延续负控与上述修复一同迁入 |
| tests/editor_reference_model/main.cc | 不整体迁入；M1 已有更新的选区、补充平面、资源和代际检查；旧 bounded CLI/replay 改动保留待审 |
| tests/engine_abi/CMakeLists.txt、contract_tests.cc | legacy parity 扩展仍保留在原工作区/备份；M1 现有 C ABI 测试实际执行，不伪称新 parity 已接入 |
| tools/installer/build_bootstrapper.ps1 | /MT 与独立 runDir 已覆盖旧改动，不重复引入 |
| docs/architecture/overview.md | 吸收有效状态修正并按当前 M1 重写相关条目 |
| docs/product/local-gboard-roadmap.md | 按新任务顺序维护，补回完整产品范围 |
| docs/reports/LOCAL-GBOARD-HANDOFF.md | 更新为 M1 收口接力，不沿用已失效的 R0/R1 优先事项 |
| docs/reports/LOCAL-GBOARD-R0-R1.md | 历史报告保留在原工作区与备份，不移作当前成绩 |
| docs/testing/ai-selftest-contract.md、product-acceptance-matrix.md | 更新到实际 M1 能力，移除尚未迁入的 CLI 声称 |

## Files added or modified in M1

- `platforms/windows/tsf_edit/composition_writer.cc`
- `tests/windows/tsf_edit/composition_tests.cc`
- `docs/adr/0006-adaptive-candidate-ranking.md`
- `docs/architecture/overview.md`
- `docs/architecture/language-packages.md`
- `docs/product/requirements.md`
- `docs/product/release-gate.md`
- `docs/product/local-gboard-roadmap.md` (new in M1)
- `docs/testing/product-acceptance-matrix.md` (new in M1)
- `docs/testing/ai-selftest-contract.md` (new in M1)
- `docs/reports/LOCAL-GBOARD-FIRST-PRODUCT.md` (new)
- `docs/reports/LOCAL-GBOARD-HANDOFF.md` (new in M1)

原工作区的所有未提交文件均未修改；build 下的备份、构建和证据不加入 Git。
M1 本轮最终 diff 和 5 个新增文档的校验副本另存于证据根的 `final-tracked.patch`、
`final-untracked/`，便于在不提交、不切换工作区的前提下恢复本轮结果。

## Actual defect and implementation

本轮未重写 df2144a 的 uncertain-write 恢复。实际新发现是右边界修复只存在于旧工作区。
M1 的 ReplaceToken 匹配 token 与左边界后直接写入；caret 在 `hel` 后、右侧仍有单词、
邮箱、combining mark 或 ZWJ 时会错误替换前缀。以四个保存的合成负控覆盖测试源、保持
生产 writer 不变：CTest 退出 8，底层程序退出 5，65 个断言中 16 个失败。

修复在同一个 TSF edit cookie 下克隆右端范围、读取一个 UTF-16 码元，拒绝 ASCII token
延续、低代理码元、连接符及 Windows 标记的组合音标；移动零码元时必须与 GetEnd 相符。
读取或边界验证失败则拒绝写入。四个负控要求文本完整且 SetText 调用增量为零。
修复覆盖的完整编辑层 30/30、退出 0，随后迁入实际 M1 源码。
实际入口再次 configure/build/CTest 均退出 0，30/30。原始 writer 的 Git blob 与重现时
工作字节哈希完全一致，另存为 build 下的 baseline 快照；迁入后重跑该独立旧实现仍退出 8，
证明重现不依赖把实际源码回退。原工作区 diff 和全部副本再次逐字节验证，退出 0。
这是有界局部保护，**不是 Unicode 18.0 UAX #29 合规**。

实际来源：`composition_writer.cc` 的 CheckTokenRightEdge/ReplaceToken；SDK `msctf.h`
（10.0.26100.0）ITfContext::GetEnd:3445、ITfRange::ShiftEnd:5786、CompareEnd:5838。
检查了本地头文件，未依据记忆推测 API。没有改第三方 checkout。

拒绝的替代：整体覆盖旧 oracle、重写已修复的 uncertain-write、删 real_focus、放宽断言、
增加等待或放宽 clean SHA/receipt/installer 门槛。ADR 0006 已纠正为实际后端接线状态，
顺序 prior 与 0.25 personal/negative 是工程默认权重，未宣称语料校准。

## Executed commands and evidence

证据根：`build/m1-product/completion-20261205/`。原始命令参数、退出码、日志、源身份、
inventory、JUnit 与合成样本分别保留，不能将下表中重复/重叠套件相加冒充唯一测试总数。

| 已执行命令/阶段 | 真实结果 |
| --- | --- |
| git fetch origin | 0 |
| Root/Backend 首次 configure（额外传 -A x64） | 各 1：旧缓存 platform 为空；保留原缓存、按既有配置重跑，不删除构建树 |
| python -B build/m1-product/completion-20261205/run_suite.py root Debug . | 0；configure/build/inventory/CTest 分别 0 |
| python -B build/m1-product/completion-20261205/run_suite.py backend Release tools/backend | 0；configure/build/inventory/CTest 分别 0 |
| 正式 build_product.ps1，未修改 M1 的完整 Release | 8；configure/build/inventory 各 0，CTest 8，后续收据不签发 |
| 未修改 writer + 四个右边界负控 | configure/build 0，CTest 8，底层 5；完整日志与 before-junit.xml 保留 |
| 修复覆盖的完整编辑层 | configure/build/inventory/CTest 各 0；30/30 |
| 原命令单独复跑 product.policy.release_gate_normal | 0；1/1，196.82 秒，未改源码/断言/时限 |
| build_helper.ps1，旧 m1-product 目标 | 1：File.Replace 无法移除被替换文件，不报告成功 |
| 同一 build_helper.ps1，build/m1-installer-completion | 0；真实 helper 和 format-4 收据；政策测试通过 |
| tools/build_librime_baseline.ps1 -RepoRoot D:/EpoGO -Mode english-completion，经 Git 环境保留入口 | 0；已安装 Utility 模块显式导入；真实构建、来源和 DLL 收据 |
| 法语 evaluator，134 cases / warmup 1 / repeat 2 | 0；样本、JSONL、命令与统计脚本保留 |
| 正式 build_product.ps1，修复后完整 Release | 8；configure/build/inventory 各 0，CTest 8，1266.43 秒；唯一失败 real_focus |
| run_suite.py root Debug .，修复后重建/全量 | 0；108/108，223.21 秒；首次证据已另存 baseline-root/ |
| run_suite.py edit-layer Release platforms/windows/tsf_edit，实际源码 | 0；30/30，6.72 秒，非覆盖构建 |
| run_stress_reference_model.ps1 -RepoRoot D:/EpoGO -BuildDir D:/EpoGO/build/m1-product -Development | 0；500000 操作、零差异，四项受控资源限制通过 |
| stage_product.ps1，同一 m1-product、completion-package、-StrictPaths、真实 backend resources | 1；拒绝无 verified Release 收据；没有创建候选包 |
| check_release.ps1，同一 m1-product/completion-package、internal-unsigned | 1；completed，technical_ready/acceptance_ready/release_ready/distribution_authorized/signature_verified 全 false |
| python -B build/m1-product/completion-20261205/read_ci.py | 1；GitHub check-runs 与 workflow-runs 两个 GET 均 HTTP 403，当前远端 CI 未核验 |

原始正式产品命令为 `python -B tools/ci/preserve_git_environment.py -- powershell.exe -NoProfile
-ExecutionPolicy Bypass -File tools/product/build_product.ps1 -RepoRoot D:/EpoGO
-BuildDir D:/EpoGO/build/m1-product`；CTest 使用已安装 VS 工具。
Root/Backend 的精确 configure/build/ctest 参数在 `root-commands.json`、`backend-commands.json`。

| 未修改 M1 的实际 suite | Registered | Executed | Passed | Failed | Skipped |
| --- | ---: | ---: | ---: | ---: | ---: |
| Root Debug | 108 | 108 | 108 | 0 | 0 |
| Backend Release | 61 | 61 | 61 | 0 | 0 |
| Product Release | 268 | 268 | 266 | 2 | 0 |
| 修复覆盖编辑层（另一次运行） | 30 | 30 | 30 | 0 | 0 |

| 修复后实际源码的 suite | Registered | Executed | Passed | Failed | Skipped |
| --- | ---: | ---: | ---: | ---: | ---: |
| Root Debug | 108 | 108 | 108 | 0 | 0 |
| Product Release | 268 | 268 | 267 | 1 | 0 |
| 实际 standalone edit-layer Release | 30 | 30 | 30 | 0 | 0 |
| 新 helper ownership policy | 1 | 1 | 1 | 0 | 0 |

Backend 本轮完整运行 61/61；后续只改 TSF writer/test 和文档，没有假称又跑了一遍 Backend。
后端源码未变，重建前后 Rime DLL SHA-256 也相同。所有计数来自实际 inventory 与 JUnit，
汇总为 `test-summary.json`；失败控制、重跑和重叠套件不相加。原始完整 LastTest.log 保留。
修复后源身份是 `df2144af0218fa79f5fa68904bd0be77fd000590+dirty.3bc758a8a195`，
runtime source SHA-256 为 `3bc758a8a195a50e3ff374b035edd6e52fa8d8f93a17dc928f0edfcd5a320ba1`。
两轮各自的 source/commands/inventory/JUnit 在 baseline-product/、final-product/ 中。
本文件补录结果会改变 repository 摘要；它不产生新的正式全源收据，runtime 源码未再改变。

产品失败：real_focus 为后台无法取得真实前台；release_gate_normal 为初始报告 File.Replace
失败，原命令复跑通过。两次失败都保留，不用补跑改写首轮成绩。文件替换根因未确定；
不能把复制出的旧 JSON 当作该失败案例的新报告。独立只读审查未找到可证实的内部锁泄漏。
当前 50 轮 binding stress、multilingual prediction、replacement faults、lease lock、
observed retire、observer/coordinator、设置/注册假后端/UI/隐私均由真实库存执行；
受控测试不是已安装宿主证据。
修复后这些重点项再次通过：binding stress 184.54 秒、multilingual prediction 65.89 秒；
replacement faults、observed_retire_roundtrip、observer/coordinator、撤销与卸载路径亦通过。
修复后发布策略 normal/can-fail 全部通过；首次文件替换失败依然作为未查明原因的 finding 保留。

## Languages, resources and quality

| 语言 | 工程实现/资源 | 仍缺的产品验收 |
| --- | --- | --- |
| English | en-US，词法、词形、拼写、缩写、分段、N-gram/上下文与补全 | en-GB、完整功能、可撤销自动纠错、独立质量及跨应用验收 |
| Chinese | Rime Pinyin/Zhuyin 与统计候选；当前 zh-Hans-CN 有受控 binding | 完整地区、方案、语言学质量、已安装宿主 |
| French | fr-FR Hunspell、重音/词形辅助、统计模型 | fr-CA、完整语法与质量、宿主 |
| Spanish | 没有真实后端 | es-ES/es-MX 全部引擎与产品验收 |
| Japanese | Romaji/Kana 与 Mozc 数据驱动解码、连接矩阵 | 未知词/重写/语法/部分确认与完整质量；不能称完整 Mozc |
| Korean | 2-set 组合、词法候选与统计预测 | 完整词尾/助词/分词、Android 布局及宿主 |
| German | 没有真实后端；英文 QWERTZ 不是德语实现 | de-DE 语言处理与产品验收 |

中文细分：zh-Hans-CN 的 Pinyin/Zhuyin 为受控实现；Wubi 未实现；zh-Hant-TW 的
Zhuyin/Pinyin unverified、Cangjie absent；zh-Hant-HK Cangjie absent、Zhuyin unverified；
yue-Hant-HK Jyutping absent。没有把简繁转换当地区支持，没有放开未验证 profile。
`language-readiness.json` 是五语言内部 payload 合同，`capability-matrix.json` 不声称
host_verified；本轮核对并保留其状态，没有通过改 manifest 伪造七语言完成。

本地资产：既有五语言统计模型、英文 42356 行词表、日文清单记载 1289076 行词汇与矩阵，
以及 Rime/Hunspell 资源。数量来自实际清单，不等于完整语料模型或语言支持。
神经产品路径仍默认不下载、不加载、不推理，未添加/获取权重或实现新模型管理器。
Tier B、绝对质量门槛、公开资源再分发审批未完成。没有用保留集反复调参或声称超过 Gboard。

法语当前受控测量：134 个固定新前缀，268 次缓存命中；首查询 P50/P95/P99
13.8674/28.4451/36.0880 ms；缓存命中 3.0752/5.9437/7.5002 ms；
13 个资源 profile 加载 2598.2322 ms、峰值工作集 470863872 bytes。
与先前优化实现的 134 行候选菜单完全相同；没有减少候选或搜索预算。
此次与其他回归并发，不是隔离性能认证，不建立最坏延迟保证；按需加载和内存预算仍待完成。

修复后开发模式编辑器的资源结果：峰值工作集 15466496 bytes，峰值 private 3624960 bytes，
保留增长分别为 114688/139264 bytes；五种子各 100000 操作、零差异、无残留 store/sink。
压力、自检和两个预期失败控制的四项 native JUnit 均满足各自退出码协议，没有跳过。
`stress-reference-model/run-20261205T054022138Z-955755bf01204cef8508210448d0603d/` 保留
全部 replay、测量、资源采样、资源政策绑定和命令。这不是 package-bound stress 或宿主 soak。

## Packaging, hosts, privacy and release blockers

真实产品 EXE/TSF、引擎 DLL 和 helper 已有构建链。helper 的新收据位于
`build/m1-installer-completion/helper-build.json`，helper 可执行文件 SHA-256 为
`6d3ce12f133ce6e596b50b65f79240c293db0c63a1f00c6ebbf1a883f826e276`。
修复后源码为 HEAD 加未提交 diff，不能冒称干净 SHA。正式 product receipt 需要全量零失败；
MSI 要求完整 clean SHA（build_msi.ps1:213）。不通过剥掉 dirty 后缀或复用旧 MSI/EXE 交付。
当前候选的 package.manifest、对应源码、MSI、EXE bootstrapper 尚未生成。
`development-artifacts.json` 保存本次 EXE、TSF、Rime、helper 及收据的完整 SHA-256、字节数
和 tested source 身份；它明确是开发产物记录，不能冒充 package.manifest 或发布收据。

Notepad、Win32、Chrome/Chromium、Edge、Word（未探测是否安装）、密码/多行/contenteditable、
真实撤销/选区/焦点、安装升级/Repair/回滚/卸载、多用户和 1800 秒交互 soak：本轮全部未执行。
未运行 UAC、系统注册或修改默认输入法。Android 没有服务/JNI/NDK 构建或 APK，也无模拟器/设备成绩。
实际前台命令见接力文档，只有负责人完成后才能记 10/10；安装验收还需明确的隔离环境授权。

brief 中“产品持久写入仍关闭”是旧状态：M1 已有默认关闭、显式授权后启用的路径；
本轮复用且未修改。权限依靠实时字段 capability 和可撤销 generation，不声称 OS 字段锁。
Windows 普通 TSF DLL 的离线是架构/依赖保证；Android 必须省略 INTERNET 才有平台限制，
当前没有 APK 可验证。不记录用户真实输入，未下载神经模型、开启学习或收集私人文件。
根 LICENSE/AGPL-3.0-only 与许可决定保持原样；第三方数据/模型各自保留许可，公开分发未批准。

公测阻塞：前台正式收据、可冻结的干净候选、当前包和对应源码、授权宿主/生命周期/soak、
七语言和中文地区/方案、Android、合法冻结质量集/阈值、资源预算、保护 runner 全层 CI、
签名、再分发/法域与产品范围批准。没有改保护分支或 runner 设置、公开上传或对外分发。

独立 AI agent 已做只读第二轮源码/构建链审查，未执行测试或实际红队；其意见不是测试证据。
下一轮唯一优先任务见 [接力记录](LOCAL-GBOARD-HANDOFF.md)：先收口 M1 前台验证和候选身份，
不跳到通用 grapheme、排序扩展、神经模型或 Android。
