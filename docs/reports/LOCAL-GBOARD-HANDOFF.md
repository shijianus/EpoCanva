# Local Gboard handoff — FIX-248D1，2026-12-07

当前状态：**TRACE_BUILD_PASS**；根因仍为 **ROOT_CAUSE_NOT_PROVEN**。
先读 [FIX-248D1 诊断检查点](M1-FIX-248D1-ROMAJI-TRACE.md)。
实际工作树 `D:/EpoGO`、分支 `codex/windows-usable-m1`、HEAD
`df2144af0218fa79f5fa68904bd0be77fd000590` 均已核验。

本轮仅修改 `tests/windows/tsf_product/product_sink_tests.cc` 的测试诊断，以及本接力文件和
新增 `M1-FIX-248D1-ROMAJI-TRACE.md`。已增加真实 TSF 焦点 sink、测试 HWND 同步焦点消息观察、
已有消息泵返回后的状态变化缓存、512 条有界轨迹及超时完整保留轨迹输出。
记录 QPC、接收序号、HWND、DM/Context identity、绑定 generation/invalidation/loss reason、
host revision、work identity 和候选版本；各阶段及 EndCase-cleanup 独立标注。
接收顺序不代表源事件发生顺序；回调状态明确是 cached sample，Observer loss 仅为快照变化。
覆盖从 BeginCase 返回后开始；没有主动改变焦点、触发编辑、放宽断言或恢复旧绑定。

定向构建与静态核验退出码均 **0**，仅编译/链接测试 EXE。
最终 Runtime SHA：`3c5b599fa97ba8e44422620c1c0e34cbdb0b47604751d22902193d27fb24a3f6`。
新 EXE SHA：`4e4935fca1dec7edf41368b9441d3851c149a5ec9d29efa2783f8e9eb9c3c286`。
正式产品 DLL SHA 保持 `c012dba39827aae3859c8cd711a268c06120fa3a97271b5353da9a73c6afac35`；
direct-sink DLL、Rime、词表、61 项资源和 CMake cache 均未变。
证据仅在 `build/m1-fix-248/248d1/trace-build-20261207T001152358073Z-cc3c3fc0/`，
交付后的 Repository SHA、完整增量、原始命令和退出码分别见该批次 identity、diff、command JSON。
原有修改、3,004 个历史证据文件、历史退出 **14** 和最新 B 三次退出 0 均保留。

下一步：使用此新诊断身份及全新 run-root，只执行 Japanese Romaji 单项诊断，
保留真实失败时超时前轨迹与独立标注的 EndCase 清理；有失败证据后再决定修复层。
本轮全部测试 **NOT_RUN**，未安装、注册、commit 或 push；到此停止。
不能标为 Romaji 修复通过、M1 PASS 或 Public Beta PASS。

以下 FIX-248C 及更早内容按历史检查点保留，不作为本轮产物身份或执行安排。

## Local Gboard handoff — FIX-248C，2026-12-07

当前状态：**ROMAJI_FIX_BLOCKED**；历史 Japanese Romaji 故障的根因仍为
**ROOT_CAUSE_NOT_PROVEN**。先读 [FIX-248C 报告](M1-FIX-248C-ROMAJI-REPAIR.md)、
[FIX-248A](M1-FIX-248A-ROMAJI-DIAGNOSTICS.md) 和
[最新 FIX-248B](M1-FIX-248B-ROMAJI-REPRODUCTION.md)。
最新 B 实际为 `NOT_REPRODUCED`，三个独立单项均退出 0；它没有取得已证明的根因。

实际工作树仍是 `D:/EpoGO`，分支 `codex/windows-usable-m1`，HEAD
`df2144af0218fa79f5fa68904bd0be77fd000590`，当前运行时源码身份
`df2144af0218fa79f5fa68904bd0be77fd000590+dirty.66268d340726`。
产品 DLL、direct-sink DLL、EXE、Rime 和 61 项资源与最新 B 交付一致。
完整 SHA 和文档更新后的 Repository SHA 分别见本轮 `entry-identity.json` 与
`delivery-identity.json`；证据根为
`build/m1-fix-248/248c/review-20261206T235813067561Z-ccade5e4/`。
本轮完整增量为 `fix248c-complete.diff`，仅含三份报告；原 OneDrive 工作树没有写入。

历史失败原始退出 **14**、菜单超时和 `bound=0` 继续保留，不能被 B 的后续成功覆盖。
B 的输入后全文均为 `nihon`、折叠选区双端均为 UTF-16 code-unit offset 5，
候选中有 kind 5 的 `日本`，显式选择后全文为 `日本`（2 个 UTF-16 code units）。
这些是诊断运行的成功证据，不能记为 C 的修复后三次通过。
C 没有修改运行时、夹具或断言，没有构建；修复后 run-1/2/3 均为 `NOT_RUN`、无退出码。

后续修复的准入证据是当前诊断版本的一次真实失败：完整 A–G 轨迹、输入后的全文与选区、
Win32 focus、DM/Context canonical identity、当前 binding generation 与撤销原因，
以及能够区分测试宿主和真实产品生命周期的可重播条件。现有成功日志无法补足这些失败现场。
在此之前没有证据选择增加焦点恢复、改绑定策略、Decoder 或 Fusion。
若后续确认根因并完成最小修复，再对同一最终源码、产品 DLL 和资源身份连续执行三次
profile 4 的 Japanese Romaji，使用独立 run-root，任一次失败立即停止。
候选公开快照有效不等于真实 popup 可见，后者及内部后端计数仍是证据缺口。

当前不能进入完整 M1、三轮 multilingual 或 Binding Stress，不能标记
`ROMAJI_FIX_PASS`、`READY_FOR_FULL_M1_ACCEPTANCE`、M1 PASS 或 Public Beta PASS。
这些范围本轮均未运行；没有 commit、push、merge、tag 或 PR。

以下是 FIX-247 TASK C 的历史交接，保留原始失败与门槛，不作为当前诊断身份或执行安排。

## 2026-12-06 历史交接：FIX-247 TASK C

当前状态：**BLOCKED_TASK_A_AND_TASK_B_PREREQUISITES**。本轮停在前置证据门槛，
等待负责人审定。不能标记 `READY_FOR_FULL_M1_ACCEPTANCE`、M1 PASS 或 Public Beta PASS。

目标为已登记的 `D:/EpoGO` worktree，分支 `codex/windows-usable-m1`，HEAD
`df2144af0218fa79f5fa68904bd0be77fd000590`，候选
`df2144af0218fa79f5fa68904bd0be77fd000590+dirty.3f7e17f29bdf`。
原 OneDrive 工作区及其 8 个修改、5 个新增文档保持原样；原有备份仍在其
`build/reconciliation/20261205-130816/`。不切换或覆盖工作区。

先读 [FIX-247 证据核对报告](M1-FIX-247-FOCUS-RECOVERY.md) 和
[产品报告的当前状态](LOCAL-GBOARD-FIRST-PRODUCT.md)。当前原始证据为：

| 检查 | 真实状态 |
| --- | --- |
| 双失焦、启动/已绑定后恢复、旧候选/version/generation 拒绝 | 独立诊断 PASS，退出 0；不是完整正式验收 |
| TASK A 独立语言用例 | 7 PASS / 1 FAIL / 9 NOT_RUN；第 8 项 Japanese Romaji 退出 14 |
| TASK B 三轮完整 multilingual | 全部 NOT_RUN；前置预检退出 3，正式测试未启动 |
| Binding Stress | 本轮 NOT_RUN；前置失败，无测试退出码 |
| 当前候选完整 268 项 M1、真实前台 10 次 Focus | 未执行 |
| verified 产品收据、当前 MSI/EXE | 未生成/未完成 |
| 真实安装、系统注册、宿主及生命周期验收 | 未获隔离环境和安装动作授权 |

不能把 TASK A 审计程序的退出 0 当作 17 项产品通过。Japanese Romaji 原始日志是菜单等待
失败：`open=0 items=0 token=0 input=0 expected_token=5 ... bound=0 engine=1`；
没有进入候选选择，不能据此断言 `日本` 候选不存在。原始日志、失败检查点和双失焦诊断
均已保留；正式压力时限与真实绑定检查也保持原定义。

恢复顺序为：先由负责人确认第 8 项的处理及 TASK A 续跑安排，取得与冻结身份一致的
17/17 原始通过证据；再完成同一候选的三轮正式 multilingual；然后执行原注册的
50 cycle Binding Stress（内部 1800 秒、CTest 1860 秒）。每一步保留完整命令、实际退出码、
stdout/stderr、CTest 日志和 SHA。源码、测试、二进制或资源变化必须重新绑定证据，
不能把旧 7 项 PASS 自动归给新源码。只有全部门槛实际通过后才能重新审定 READY。

下一轮完整 M1 的命令已准备，**本轮未执行、当前仍被上述门槛阻断**。
在负责人审定并排除并发构建后，从已解锁的真实 Windows 桌面前台运行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "D:\EpoGO\tools\product\verify_m1_desktop.ps1" -RepoRoot "D:\EpoGO" -PythonExe "C:\Python314\python.exe"
```

按提示激活测试窗口标题栏并点击 Start focus verification。入口先执行完整产品构建和
268 项 CTest，成功后要求 verified 收据并追加九次真实 Focus，合计 10 次。
这条正式路径可能签发收据，必须留到下一轮；`-PreflightOnly` 只核验调用条件。
Python 修复及历史 26 项定向回归见 [预检修复报告](M1-DESKTOP-PREFLIGHT-FIX.md)，
本轮实际预检及完整 inventory 见新的 FIX-247 报告。

当前源码为 dirty 候选，全部 tracked/untracked 路径、完整补丁、逐文件摘要和最终 Repository
SHA 在 `build/fix247-task-c-20261206/`。本轮只更新四份报告，没有修复产品代码、
自动重跑失败项、commit、push、merge、tag 或 PR。若以后负责人明确批准提交，需审核、
冻结候选并按新身份重新验证；不复用旧 SHA 包。旧 File.Replace 失败的原始记录继续保留。

真实安装、UAC、系统注册、默认输入法、Notepad/Win32/Chrome/Edge/Word、
升级/Repair/回滚/卸载、多用户和 1800 秒 soak 仍须负责人明确授权隔离环境与动作。
完整产品范围没有缩小，Windows-only Beta 提案仍未批准。
Windows 普通 TSF DLL 的离线保证来自架构与依赖；Android 通过省略 INTERNET 权限取得
平台限制，当前没有 Android APK 可供核验。
