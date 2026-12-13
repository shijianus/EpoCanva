# M1 desktop preflight fix — 2026-12-05

本轮结论：**DESKTOP PREFLIGHT PASS**。已在 `D:/EpoGO` 使用真实 Windows PowerShell 5.1
修复并执行桌面入口预检；定向回归最终 26/26 通过、0 跳过，退出 0。
本轮没有执行正式产品构建、完整 268 项 CTest 或真实 Focus 验收，不签发产品收据。
M1 与 Public Beta 的完成状态没有提升。

本报告同时作为本轮接力补充：
[原接力](LOCAL-GBOARD-HANDOFF.md) 和 [原 M1 报告](LOCAL-GBOARD-FIRST-PRODUCT.md)
保留原字节；下文的显式解释器命令取代原接力中的无参数命令。

## 1. Environment and preserved workspace

- 目标工作区：`D:/EpoGO`，分支 `codex/windows-usable-m1`。
- HEAD：`df2144af0218fa79f5fa68904bd0be77fd000590`。
- Windows x64；实际 Windows PowerShell `5.1.26100.9818`。
- Python：`C:/Python314/python.exe`，实测 `Python 3.14.3`，版本命令退出 0。
- Shell：`C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe`，版本探针退出 0。
- 默认解析在当前三 Python 路径环境下选中同一个 `C:/Python314/python.exe`。
- 没有修改系统 PATH、系统配置或产品运行时代码；没有安装工具、卸载 Python、提权、
  注册输入法、安装产品、commit、push、merge、tag、PR 或发布。
- 没有重复备份旧工作区。修复前对当前 7 tracked、5 untracked 文件记录校验摘要，
  修复后再次逐文件核对，**12/12 字节哈希一致**。旧报告、旧接力和全部原有修改保留。

本轮证据根（下文所有相对证据路径以此为基准）：
`build/m1-desktop-preflight/run-20261205T100552552146Z/`。
`workspace-before.json` 和 `original-workspace-preserved.json` 保存原有修改及校验结果。
所有生成文件、临时虚拟环境和测试夹具均位于这个 build 目录；虚拟环境使用标准库
`venv --without-pip`，没有安装任何包，也没有激活环境或改变 PATH。

## 2. Files changed in this round

1. `tools/product/verify_m1_desktop.ps1` — 修改；增加可选 `-PythonExe`、`-PreflightOnly`
   和运行前环境验证，保留原正式路径。
2. `tools/product/test_verify_m1_desktop.py` — 新增；Windows PowerShell 5.1 定向回归。
3. `docs/reports/M1-DESKTOP-PREFLIGHT-FIX.md` — 新增；本报告与接力补充。

真实补丁位于证据根 `desktop-preflight.patch`，包括上述脚本、回归测试和报告。
原有其他文件未作本轮修改；build 下的证据不加入 Git。

## 3. Reproduction and implementation

在 Windows PowerShell 5.1 实际执行原表达式：

```powershell
$python = (Get-Command python.exe -CommandType Application -ErrorAction Stop).Source
$python.GetType().FullName
& $python --version
```

真实发现结果为三个路径，变量类型为 `System.Object[]`：

```text
C:\Python314\python.exe
C:\Programing\Python\Python3.11.9\python.exe
%USERPROFILE%\AppData\Local\Microsoft\WindowsApps\python.exe
```

调用时报三个路径拼接后的命令不存在，捕获后的进程退出 **1**。
独立实机重现保存在 `targeted-commands.json` 的 `actual-legacy-three-path-reproduction`。
回归 01 还用三个测试路径独立重现相同数组调用缺陷。

修复的选择与依据：

- 显式 `-PythonExe` 只验证指定路径：文件必须存在、必须为 `.exe` 文件、不能是
  WindowsApps 路径，并实际运行隔离的 `-I -B -c` 探针。检查原生退出码确为整数 0、
  单一 JSON 响应、解释器实际路径和版本；显式路径失效时直接失败，不回退。
- 未指定时枚举 `Get-Command ... -All`，按发现顺序去重，先排除 WindowsApps，
  逐个探测，返回第一个合格的单一可执行路径。拒绝把数组强转或拼接为命令。
- 本次版本校验采用仓库 Windows CI 已固定的 Python 3.14 工具链基线
  （`.github/workflows/windows-ci.yml:84` 的 setup-python 步骤，版本在第 87 行）；
  接受 Python 3 的 3.14 及以后小版本。当前已安装的 Python 3.11.9 在版本负控中被拒绝。
  这是本入口的验证基线，不声称审计了所有 Python 工具的最低语言版本。
- `powershell.exe` 同样枚举、去重并逐个检查文件和真实退出码，选择一个可运行的
  Windows PowerShell 5.1 路径。
- 检查入口、transport、build producer 和身份/库存依赖存在；用 Windows PowerShell
  自带 Parser 解析相关 `.ps1`，不执行它们的构建、写收据或注册逻辑。
- 真实调用原 `preserve_git_environment.py`，启动实际 PowerShell 子进程，检查
  成功标记与退出 0；再检查 `exit 23` 原样返回 23，防止 transport 吞掉子进程失败。
  探针会清空旧 `$LASTEXITCODE`，避免将未启动误认为成功。
- `-PreflightOnly` 在设置 Focus 环境、进入正式构建和读取收据之前退出 0。
  正式分支从 `$previous = $env:EPOCANVA_TSF_FOCUS_WAIT_FOR_USER` 起与 HEAD 版本逐字一致，
  回归 26 实际核对：完整构建/CTest、真实前台提示、九次额外 Focus、verified 收据检查
  和 finally 恢复逻辑全部保留。

没有采用只取数组字符串、执行 WindowsApps 别名、改 PATH、放宽 Focus/收据要求或用旧测试
成绩替代新脚本执行结果的方案。

## 4. Exact executed commands and exit codes

以下命令均实际执行。逐子进程参数、stdout、stderr、退出码保存在
`targeted-commands.json` 与 `regression-1/commands.json`、`regression-2/commands.json`。

```powershell
C:\Python314\python.exe --version
# exit 0; Python 3.14.3

powershell.exe -NoProfile -ExecutionPolicy Bypass -File "D:\EpoGO\tools\product\verify_m1_desktop.ps1" -RepoRoot "D:\EpoGO" -PythonExe "C:\Python314\python.exe" -PreflightOnly
# exit 0; DESKTOP PREFLIGHT PASS

powershell.exe -NoProfile -ExecutionPolicy Bypass -File "D:\EpoGO\tools\product\verify_m1_desktop.ps1" -RepoRoot "D:\EpoGO" -PreflightOnly
# exit 0; same single Python 3.14.3 executable

powershell.exe -NoProfile -ExecutionPolicy Bypass -File "D:\EpoGO\tools\product\verify_m1_desktop.ps1" -RepoRoot "D:\EpoGO" -PythonExe "D:\EpoGO\build\m1-desktop-preflight\run-20261205T100552552146Z\missing python.exe" -PreflightOnly
# exit 1; expected rejection

C:\Python314\python.exe -I -B D:\EpoGO\tools\product\test_verify_m1_desktop.py --repo-root D:\EpoGO --python-exe C:\Python314\python.exe --evidence-dir D:\EpoGO\build\m1-desktop-preflight\run-20261205T100552552146Z\regression-1
# exit 1; 25/26 passed, 0 errors/skips; test error-message wrapping assertion failed

C:\Python314\python.exe -I -B D:\EpoGO\tools\product\test_verify_m1_desktop.py --repo-root D:\EpoGO --python-exe C:\Python314\python.exe --evidence-dir D:\EpoGO\build\m1-desktop-preflight\run-20261205T100552552146Z\regression-2
# exit 0; 26/26 passed, 0 errors/skips; 72.474 seconds

git -C D:\EpoGO diff --check
# exit 0
```

机器证据中的 `powershell.exe` 参数为上文已验证的绝对系统路径。
首轮回归 24 已经正确取得脚本退出 1，但 PowerShell 将 `expected 23, got 0` 折行；
只将回归断言改为合并输出空白后比较，再实际重跑全部 26 个定向用例。
保留 `regression-1` 的失败日志，未修改产品脚本以迎合该断言。
两轮完整 unittest 输出另存 `regression-1/unittest.log`、`regression-2/unittest.log`。

证据整理脚本首轮退出 1：误把新增文件的 `git diff --no-index --check` 无诊断退出 1
当成必须返回 0；该模式的 1 表示文件有差异。修正整理脚本的预期，并同时要求检查输出为空。
原始记录保留在 `finalization-commands.json`，最终整理命令及真实退出码另存
`finalization-commands-2.json`；没有因此修改产品脚本或删除失败记录。
新增文件的普通 `git diff --no-index` 也实际退出 1，完整 diff 正常保留。

## 5. Complete regression results

下表退出码为回归 2 所记录的被测命令退出码；预期拒绝的 **1** 也是通过结果。
所有断言均实际执行；套件汇总见 `regression-2/summary.json`。

| # | 用例 | 被测命令退出码 | 断言结果 |
| --- | --- | ---: | --- |
| 01 | 旧数组被当成一个命令，缺陷重现 | 1 | PASS |
| 02 | 显式真实 Python | 0 | PASS |
| 03 | 当前多 Python 环境默认解析 | 0 | PASS |
| 04 | 含空格的真实 Python 可执行路径 | 0 | PASS |
| 05 | 多候选、重复路径，按顺序只选一个 | 0 | PASS |
| 06 | 显式解释器不依赖 Python 自动发现 | 0 | PASS |
| 07 | 不存在的显式路径，无静默回退 | 1 | PASS |
| 08 | 目录不能作为可执行文件 | 1 | PASS |
| 09 | 存在但不可执行的 `.exe` | 1 | PASS |
| 10 | 实际原生版本探针非零退出 | 1 | PASS |
| 11 | 实际 Python 3.11.9 版本不符合入口基线 | 1 | PASS |
| 12 | 默认跳过无效和旧版本候选 | 0 | PASS |
| 13 | WindowsApps 夹具解释器可运行仍被显式拒绝 | 控制 0；入口 1 | PASS |
| 14 | WindowsApps 候选排首位仍被跳过 | 0 | PASS |
| 15 | 只发现 WindowsApps 候选时失败 | 1 | PASS |
| 16 | 未发现 Python 时失败 | 1 | PASS |
| 17 | 多 PowerShell 路径只选择单一有效项 | 0 | PASS |
| 18 | 无有效 PowerShell 时失败 | 1 | PASS |
| 19 | 带空格仓库与解释器；构建触发标记/收据检查 | 0 | PASS |
| 20 | 调用脚本有 PowerShell 语法错误时失败 | 1 | PASS |
| 21 | 缺失 transport 时失败 | 1 | PASS |
| 22 | 真实 transport 因无效进程 Git 配置退出 2，入口拒绝 | 1 | PASS |
| 23 | transport 未启动子进程却返回 0，入口拒绝 | 1 | PASS |
| 24 | transport 吞掉子进程失败码，入口拒绝 | 1 | PASS |
| 25 | 安装/注册命令触发标记未被调用 | 0 | PASS |
| 26 | 原正式构建、Focus 和收据逻辑逐字保留 | git show 0 | PASS |

两轮均对真实 `build/m1-product` 的 **7184 个文件**记录路径、字节数、写入时间，
并对 JSON/XML/日志/文本证据计算内容 SHA-256；运行前后完全一致，见各轮
`product-before.json`、`product-after.json`、`product-unchanged.json`。
隔离仓库测试确认未创建 build 目录、构建触发标记或任何产品收据。
没有生成伪造的 verified 收据；负控只创建测试脚本/无效可执行文件，不签发产品证明。

本轮没有运行完整构建、268 项产品测试、九次额外 Focus、安装或注册。
旧报告的 267/268 和真实 Focus 阻塞是历史证据，不能归到新脚本名下。

## 6. New candidate identity

使用现有 `tools/product/build_identity.ps1` 的 `Get-ProductSourceIdentity`，实际退出 0：

- HEAD：`df2144af0218fa79f5fa68904bd0be77fd000590`。
- 新 dirty candidate：`df2144af0218fa79f5fa68904bd0be77fd000590+dirty.4e23af6ac695`。
- runtime source SHA-256：`4e23af6ac695ce206d61d6b79c95d97837ed03164c644530b944701440875c2e`。
- source inputs：607；该范围按现有 producer 包含工具和测试，所以本次脚本/回归修复会改变它。
- 本报告新增前的 repository SHA-256：
  `2fb51dc424b113f3fddd46b65d043ae9e2f4410147de356d9e53bc25da91b1eb`，
  原始结果为 `identity-before-report.json`；此值不作为最终交付的全仓库摘要。
- 本报告和补丁完成后的最终 repository SHA-256，由相同 producer 实际重算并保存在
  `final-source-identity.json`，交付回复列出完整值。该摘要包括本报告本身，不能把最终值
  回写入报告再称摘要不变；最终 JSON 位于 Git 忽略的 build 目录。

原候选 `+dirty.3bc758a8a195` 及其所有历史源身份、JUnit、日志保留，不作为本次脚本的新证明。
机器证据只是预检和源码身份记录，不是 verified 产品收据。

## 7. Foreground handoff and remaining blockers

预检已经实际通过。下一步由负责人在解锁的真实 Windows 桌面前台执行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "D:\EpoGO\tools\product\verify_m1_desktop.ps1" -RepoRoot "D:\EpoGO" -PythonExe "C:\Python314\python.exe"
```

按原提示激活测试窗口标题栏并点击 Start focus verification；完整正式构建、CTest 和
九次额外真实 Focus 均须实际成功，才能将真实 10/10 结果与对应产品收据记入下一轮。
本轮没有代替负责人执行这条正式命令，也没有绕过真实 Focus。

剩余阻塞仍为真实前台验收、与当前源身份绑定的 verified 产品收据及原 M1/发布流程的
其他既有门槛。本预检只证明解释器、Shell、相关脚本和 transport 调用条件成立，
不证明编译器/引擎资产的完整构建或已安装宿主验收完成。没有发现需要安装新工具的预检阻塞。
