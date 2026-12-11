# Local Gboard 自测契约

所有输入为仓库测试夹具或固定 seed 生成的合成数据。退出码和实际测试库存决定结果。

| 层 | 执行入口与证据 |
| --- | --- |
| T0 静态 | 正式 MSVC 构建日志检查告警。用 `run_offline_privacy.ps1` 检查产品导入依赖、受控进程端点与合成隐私字段。检查 C ABI 异常边界和产品持久化开关。 |
| T1 语言 | `tools/test_english_integration.ps1` 使用原版与英文 librime，核对真实候选、提交、大小写、撇号、连字符、空格、技术标记、词表、拼写及能力扩展。产品 Release CTest 另覆盖混合文字、候选回退和应用层输入。 |
| T2 编辑 | `editor.reference_model.stress` 经真实系统 TSF manager 与受控 text store 比较独立 Unicode 标量文档和实际 UTF-16 文档、选区及组合状态。独立编辑套件核对替换调用次数。产品 sink 用例覆盖控制键、候选版本、焦点、队列与生命周期。 |
| T3 随机与负控 | 五个默认 seed，各 100,000 个事件。支持指定非零 seed、显式事件数、数字回放与有界失败缩减。省略写入变异须使进程返回 1，坏输入返回 2。 |
| T4 已安装宿主 | 单独记录授权环境中生命周期、真实普通/密码字段、记事本、Win32、浏览器输入框/多行/contenteditable、代码编辑器和多显示器。 |
| T5 性能 | Release 的英文词表及建议基准、编辑 oracle 的事件吞吐与进程资源。安装后延迟和长时 soak 独立采样。 |
| T6 对抗自审 | 读实际差异，先跑缺陷回归取得失败，然后修复并复测。使用省略写入变异覆盖失败判定、缩减与再现。 |

正式 Windows 入口见 [acceptance-producers.md](acceptance-producers.md)。根工程还直接注册不依赖 Rime 的九个 Session 协议用例。跨接口等价性用 `engine_abi.legacy_parity`，依次用相同 DLL 和已部署 schema 比较大小写补全、拼写、候选顺序及实际单次提交。

在构建好 Release 后，从仓库根目录复现同一随机输入：

```powershell
$h = './build/local-gboard-root/tests/editor_reference_model/Release/epocanva_editor_reference_tests.exe'
$ev = './build/local-gboard-root/editor-replay'
New-Item -ItemType Directory -Force $ev | Out-Null
& $h --seed 0x123456789 --ops 10000 --report "$ev/seed.json"
& $h --replay "$ev/seed.json.seed-1.replay" --report "$ev/replay.json"
& $h --self-test --report "$ev/mutation.json"
& $h --replay "$ev/mutation.json.replay"  # 预期退出 1
```

`--ops` 允许 1 至 100,000 个事件，只与 `--seed` 一起用。单 seed 执行上限为 120 秒，在事件间检查。缩减预算为 30 秒，保留同一失败结果，只有负控断言缩减到一个操作。全序列和缩减结果分别保存。回放文件由四个无符号十进制数字组成，记录事件种类及三个生成用操作数，禁止真实用户文本。回放报告的 seed 为 `null`。CTest 时限继续约束进程，单个系统调用可先消耗自己的超时预算。
