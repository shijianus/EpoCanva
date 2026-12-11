# LOCAL-GBOARD-R0/R1 工程报告

2026-12-04（Asia/Taipei）。结论 **PARTIAL**。

## 1. 环境和 BASELINE

Windows x64，OS build 26200，24 个逻辑处理器。VS 2022 Professional，MSVC 19.44.35209、SDK 10.0.26100.0、CMake/CTest 3.31.6-msvc6、Python 3.14、PowerShell 7.6、WiX 6.0.2+b3f3403。编译使用 C++17。正式 Windows 产品、librime 及独立编辑/ABI Release 工程使用 x64 静态 CRT。根工程按既有 Debug preset。Notepad、Chrome、Edge、VS Code 均已探测存在，宿主验收还需要明确授权的隔离环境。

分支 `feat/internal-acceptance-round`，HEAD `3401bf40c8701032fcf08cb8b886f2d17b50a71e`，开工前工作区和暂存区干净。当前阶段基于已有工程和 `docs/task-briefs/` 的历史交接，W3-B 的 152 项仅作历史比较。当前源码可见两套自有 C ABI、会话实现、五语言资源接入、TSF 协调器及内部安装工程。

| 优先级 | 状态 | 基线发现与当前证据 |
| --- | --- | --- |
| P0 | CONFIRMED → VERIFIED | 旧替换只检查光标左侧的预期文本。真实 TSF 测试确认会改写单词前缀、邮箱前缀、组合音标和 ZWJ 前的 token。补上写锁内的右侧检查后，四种情形都在 SetText 前拒绝。 |
| P0 | BLOCKED | 当前内部候选的已安装宿主原文、敏感字段及默认输入法保护需要隔离验收。 |
| P1 | CONFIRMED → VERIFIED | 启动环境向 Windows 子进程传播 Git 配置时丢失空值。初跑使用 Windows PowerShell 的 librime 脚本失败，根工程三项测试收到 `missing config value GIT_CONFIG_VALUE_0`。改用 PowerShell 7，且给构建/测试进程单独清除 `GIT_CONFIG_COUNT` 后复验，系统配置无改动。 |
| P1 | CONFIRMED → VERIFIED | 安装器 EXE 的编译命令原来省略 `/Fo` 与 `/MT`。现将目标文件和编译产物置于安装器构建目录并指定静态 CRT，受控编译和对象文件 `LIBCMT` 指令已实测。 |
| P1 | CONFIRMED | 产品 Release 成功编译。完整 CTest 的 7 个 sink 项出现绑定、候选就绪、队列或卸载超时。`sink_raw` 记录了合成原文完整和零内部丢失，`sink_pressure` 记录原文顺序正确但输入未达引擎就绪条件。`sink_unload_contract` 有本地 watchdog 证据，单独复跑通过。根因仍待定位。 |
| P1 | CONFIRMED | 两轮正式产品构建各有 4 个 PowerShell 策略项无法加载 `Get-FileHash`。在同一 PowerShell 进程设置 `$env:PSModulePath` 并直接调用 CTest 后，4 项定向复跑全通过。嵌套 PowerShell 启动方式仍触发正式脚本问题。 |
| P1 | SUSPECTED | 融合去重改变候选列表时，中文 Rime 的并行页条目表可能继续使用合并前顺序。证据位于 `engine/backend/backend_api.cc` 的去重重建、`rime_ordinals` 及选择路径，尚无可重现失败样本。 |
| P1 | NOT IMPLEMENTED | Android 原生 IME、JNI、APK 及可在 Android 构建的 ABI backend 当前均缺失。已有 C ABI 公共头可供跨平台调用方使用，实现依赖 Windows/MSVC。 |
| P1 | VERIFIED | `third_party/librime/CMakeLists.txt:8` 声明 1.17.0。实际 Git HEAD 与锁相同 `33e78140250125871856cdc5b42ddc6a5fcd3cd4`。上游工作区干净，四个必要子模块在固定提交，glog/gtest 为此配置的非构建项。英文组件由 CMake hook 编译进 DLL。已有 Hunspell 补丁为仓库外置可重复补丁。 |
| P1 | VERIFIED | P2.1–P2.6 分别在真实英文集成中验证补全、大小写、受保护 token、词表、空格边界、一次编辑拼写。扩展测试验证形态、缩写及英文缩合、二次编辑、分段与独立数据。已安装跨应用、真实生产质量和自动纠错撤销仍需验收。 |
| P1 | VERIFIED | W2-C 的宿主文本路径、显式替换和版本校验继续走同一 Windows 协调器。真实编辑、压力及 ABI 用例共同覆盖跨字段、重复回调、Unicode 与过期结果的受控切片。 |
| P2 | VERIFIED | 内部 Alpha 词表为 ESDB `alt12dicts/2of12full.txt` 固定提交 `7bbe293425d48a1210bf17aaf156b28ade5c2de1` 的 42,356 行转换集合。词表收录权重不等于语料频数。当前文件 502,333 字节。 |
| P2 | NOT IMPLEMENTED | 西班牙语、德语及多个已声明语言仍需各自引擎与 scheme 证据。通用扩展字素簇分段与宿主编辑、整机长时 soak、自动纠错及撤销仍缺。 |
| P3 | CONFIRMED | `docs/architecture/overview.md` 的根测试数量、librime 变体、安装与 CI 状态滞后。早期 `english-pilot-data.md` 描述历史阶段，现有内部产品另有明确词表打包路径。 |

简报与 AGENTS.md 的差异涉及工作分配顺序与许可背景。按本 brief 将本轮验证优先给英文、中文、法语、日语、韩语及通用国际化，代码仍查询唯一的 `LanguagePriority`。根 LICENSE 与现有 AGPL-3.0-only 决策记录保留，许可选择或声明仅由负责人改动。

## 2. 每个变更路径

- `CMakeLists.txt`
- `platforms/windows/tsf_edit/composition_writer.cc`
- `tests/editor_reference_model/main.cc`
- `tests/engine_abi/CMakeLists.txt`
- `tests/engine_abi/contract_tests.cc`
- `tests/windows/tsf_edit/composition_tests.cc`
- `tools/installer/build_bootstrapper.ps1`
- `docs/architecture/overview.md`
- `docs/product/local-gboard-roadmap.md`
- `docs/reports/LOCAL-GBOARD-HANDOFF.md`
- `docs/reports/LOCAL-GBOARD-R0-R1.md`
- `docs/testing/ai-selftest-contract.md`
- `docs/testing/product-acceptance-matrix.md`

## 3. 设计选择及源证据

- TSF 在自己的编辑锁内核验文本范围右边缘。拒绝 ASCII 技术 token 延续、指定 Unicode 连接符、低代理项和 Windows 标记为组合/音标类别的相邻 UTF-16 码元。右侧无字符时核对真实文档末端。读取失败时拒绝替换。通用扩展字素簇边界仍需完整分段实现。通过现有回调来执行单一 SetText，避免补写或重放。
- 继续采用现有 `epocanva_engine.h` v1、`epocanva_backend.h` v1/v2、`engine/core/engine_api.cc` 以及 `engine/backend_session/session.cc`。独立 ABI 测试依次初始化相同 Rime DLL，以真实 legacy bridge 与 C ABI 比较键处理、候选顺序、UTF-8 preedit 与显式选择后的单次提交。候选只确认当前片段时，测试显式派发一次 Return。现有 Windows 原文路径与语言排序的实现路径继续沿用。直接复制或整段迁移会绕过当前已有验证。
- 当前单位合同由 `docs/architecture/engine-abi.md`、`docs/windows/text-boundary-contract.md` 定义。librime `src/rime_api_impl.h:209–227` 的 preedit 使用 UTF-8 字节，`:309–324` 的 get_commit 读取后清除，`:1045` 为当前候选页条目。Windows SDK 10.0.26100.0 `um/msctf.h:3445,5786,5838` 声明 GetEnd、ShiftEnd 与 CompareEnd，`um/winnls.h:172,210` 声明字符分类。ABI 与编辑层分别验证自己的单位。
- 参考模型继续保存 Unicode 标量序列，通过独立编码与 TSF UTF-16 文本、选区比较。新增可指定 seed、事件上限及有界缩减。失败数据只保存生成的数值操作。根工程运行现有可移植 Session 协议测试。负控、数据格式与退出码见 [自测契约](../testing/ai-selftest-contract.md)。

## 4. 命令与结果

`$cm` 为上面 VS 实例随附的 CMake/CTest 可执行文件目录，`$vs` 为开发工具安装目录。以下均从仓库根目录执行，详细日志和 XML 在 `build/local-gboard-r0-evidence/`。发布脚本的精确子进程参数在构建收据旁的 `commands.json`。

| 命令或调用参数 | 实际退出 / 结果 |
| --- | --- |
| `git status --short --branch`、`git rev-parse --is-inside-work-tree HEAD`、`git -C third_party/librime rev-parse HEAD`、`git -C third_party/librime submodule status`、`git diff --check` | 0，固定 HEAD、源码工作区、变更状态已获证 |
| `powershell.exe -NoProfile -File tools/build_librime_baseline.ps1 -Mode baseline` | 1，启动环境的 Git 配置读取失败 |
| `pwsh -NoProfile -File tools/build_librime_baseline.ps1 -Mode baseline` 及 `-Mode english-completion` | 各 0，实际原版及英文构建、安装前缀与引擎收据 |
| `pwsh -NoProfile -File tools/test_english_integration.ps1 -EnginePrefix "$PWD/build/librime-english/rime/install" -BaselinePrefix "$PWD/build/librime-baseline/rime/install" -BuildDir "$PWD/build/local-gboard-english" -PilotLexicon "$PWD/build/english-pilot/epocanva_en_pilot.tsv" -LogTag r0 -VsInstallPath $vs` | 0，45 注册 / 45 通过 / 0 失败 / 0 跳过 |
| `cmake --preset vs2022-x64-debug --fresh -B build/local-gboard-root "-DCMAKE_GENERATOR_INSTANCE=$vs" "-DEPOCANVA_ENGLISH_PILOT_LEXICON=$PWD/build/english-pilot/epocanva_en_pilot.tsv"`；`cmake --build build/local-gboard-root --config Debug --parallel 8`；`ctest --test-dir build/local-gboard-root -C Debug --output-on-failure --no-tests=error --output-junit "$PWD/build/local-gboard-r0-evidence/root-final.xml"` | 修复启动环境后各 0，116 注册 / 116 通过 / 0 失败 / 0 跳过。初次根工程 CTest 退出 8，3 个 Git 启动相关失败 |
| `cmake -S platforms/windows/tsf_edit -B build/local-gboard-edit -G "Visual Studio 17 2022" -A x64 "-DCMAKE_GENERATOR_INSTANCE=$vs"`；`cmake --build build/local-gboard-edit --config Release --parallel 6`；`ctest --test-dir build/local-gboard-edit -C Release -R '^windows\.tsf_edit\.replace_token$' --no-tests=error --output-on-failure` | 配置及编译 0，修复前 CTest 8、探针 5，16 个断言失败。修复后同构建与全量 `ctest --test-dir build/local-gboard-edit -C Release --no-tests=error --output-on-failure` 各 0，30/30，0 跳过 |
| `cmake -S platforms/windows/text -B build/local-gboard-text -G "Visual Studio 17 2022" -A x64 "-DCMAKE_GENERATOR_INSTANCE=$vs"`；`cmake --build build/local-gboard-text --config Release --parallel 5`；`ctest --test-dir build/local-gboard-text -C Release --output-on-failure --no-tests=error` | 各 0，4/4，0 跳过 |
| `cmake -S tests/engine_abi -B build/local-gboard-abi -G "Visual Studio 17 2022" -A x64 "-DCMAKE_GENERATOR_INSTANCE=$vs"`；`cmake --build build/local-gboard-abi --config Release --parallel 5`；`ctest --test-dir build/local-gboard-abi -C Release --output-on-failure --no-tests=error` | 最终各 0，10/10，0 跳过。早期两次编译失败已修正测试成员名，首次可执行等价测试退出 8（探针 5），更正假定 Rime 选中即提交的测试逻辑后通过 |
| `epocanva_editor_reference_tests.exe --seed 0x123456789 --ops 10000 --report seed.json`；`--replay seed.json.seed-1.replay --report replay.json`；`--self-test --report minimization.json`；`--replay minimization.json.replay`；`--seed 0 --ops 1`；`--report editor-release.json` | 顺序为 0、0、0、1、2、0。最后一项 500,000 事件，无失配 |
| `cmake --build build/local-gboard-root --config Release --target epocanva_editor_reference_tests epocanva_english_language_support_tests epocanva_english_core_tests --parallel 6`；`ctest --test-dir build/local-gboard-root -C Release -L performance -V --no-tests=error` | 0、0，2/2，0 跳过 |
| `build/_local/wix-tool/wix.exe --version`；`pwsh -NoProfile -File tools/installer/build_helper.ps1` | 0、0，固定 WiX 已在位，项目注册 helper 已编译 |
| `pwsh -NoProfile -File tools/product/build_product.ps1 -BuildDir "$PWD/build/local-gboard-product" -Configuration Release` | 初次编译 1，修正新增测试成员名后 configure/build 0。完整 CTest 8，260 注册、260 执行、249 通过、11 失败、0 跳过。JSON 库存与 XML 名称集合完全匹配。生命周期、候选窗口、设置 GUI、注册模拟和密码 sink 等通过。同样参数正式复跑 configure/build 0，CTest 8，260 注册、260 执行、253 通过、7 失败、0 跳过。原文、故障注入、容量、卸载、压力用例复跑通过。复验仍有 4 个策略项、`observed_retire_roundtrip`、`sink_multilingual_prediction`、`sink_lease_lock` 失败。正式收据未签发 |
| `$env:PSModulePath = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\Modules"` 后 `ctest --test-dir build/local-gboard-product -C Release -R '^product\.policy\.(release_gate_(normal|can_fail)\|source_producer_normal\|stage_product_normal)$' --no-tests=error --output-on-failure` | 0，4/4 定向复跑。初次失败仍保留在全量 JUnit |
| `ctest --test-dir build/local-gboard-product -C Release -R '^product\.integration\.sink_unload_contract$' --no-tests=error --output-on-failure` | 0，定向复跑 1/1。完整运行的超时仍记录在原 JUnit |
| `pwsh -NoProfile -File tools/product/stage_internal_product.ps1 -BuildDir "$PWD/build/local-gboard-product"` | 0，便携诊断目录 55 文件、171,844,607 字节，其中后端 39 个文件。复制的内部 Alpha 词表摘要与固定文件相同 |
| `EpoCanva.exe --diagnose portable-diagnose.txt --user-data-root portable-diagnose-user`，使用便携目录 EXE 和证据目录绝对路径 | 2。实际报告 `package=incomplete`、`manifest=failed`、`tsf_registration=no`，符合便携路径未生成清单的合同 |
| `pwsh -NoProfile -File tools/product/stage_product.ps1 -BuildDir "$PWD/build/local-gboard-product" -AcceptanceProfile internal-unsigned -DistributionPolicy internal-only -StrictPaths` | 1，正式 Release 构建收据尚未验证。当前候选的 MSI、EXE 封装、正式包诊断及依赖包身份的隐私证据脚本无法执行 |
| `cl.exe /nologo /std:c++17 /permissive- /utf-8 /W4 /EHsc /O2 /MT /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /I<setup-image> /Fo<setup-image>/bootstrapper.obj /Fe:<setup-image>/epocanva_setup_image.exe tools/installer/bootstrapper.cc /link /SUBSYSTEM:WINDOWS` | 0。使用证据目录中的合成标识头，只编译 EXE 映像。`dumpbin /directives <setup-image>/bootstrapper.obj` 退出 0，确认 `/DEFAULTLIB:LIBCMT` |
| `dumpbin /headers /dependents /imports <portable-build>/<binary>`，对 EpoCanva.exe、epocanva_tsf.dll、rime.dll 各运行一次 | 各 0，均为 x64。三份映像的直接导入未发现 WS2_32、WinHTTP、WinINet、URLMon、DNSAPI DLL |

## 5. 性能、安全和自审

- Release 独立英文内核，42,356 行词表加载和建索引为 28.927 ms。拼写基准 13 类 × 200 次，共 2,600 次。各类 P50 为 0.1–379.3 μs、P95 为 0.1–510.5 μs，全样本最大 1,074.1 μs。扩展英文建索引含 202,155 词形，用时 199 ms。正式涉宿主按键延迟、候选端到端 P99、冷/热启动分布和长时间内存斜率待测。
- Release 编辑 oracle 五个 seed 分别为 406、359、359、375、422 ms。合计 1.921 s，约 260,280 事件/s。进程工作集样本 15,310,848–15,753,216 字节，句柄首尾 163 → 164，最后四个 seed 均为 164 → 164。此窗口包括受控 TSF 资源建立、释放、撤销、文档编辑与比对，时长不足以鉴定长时间泄漏。
- 新文本判断只使用同一 TSF 编辑锁下的相邻码元，没有新增内容日志、学习写入、网络调用或文本持久化。项目 TSF 的学习写入仍由 `ProductLearningWritesPermitted` 的门控制。Windows 普通 TSF DLL 的离线性由依赖、源码、构建及现场复验提供架构保证。Android 可通过省略 INTERNET 权限取得平台强制约束，本阶段无 Manifest 合并或 APK 样本。
- 单 agent 对抗自审发现上述文本损坏和安装对象文件路径问题。失效负控与真实文档回归均用合成数据。已见编译告警包括根 fusion 测试 C4996 和产品候选 UI 测试 C4458。
- 便携诊断用 Release 产品 EXE 的 SHA-256 为 `4ccdcb2b6eb71e8ccf08f53ef01fe3ce14c067930e07e455168ef7c6213ccc55`，TSF DLL 为 `83db5c77306dab4dcde8d77813cc48201c3433cf78284da876de65ed5a4d7a2c`。该目录的产品版本 `0.2.6-w3b`，当前构建身份带 `+dirty.c887d28ce5d4`。
- SHA-256 原版 DLL `f20783ccc6a71285ca0c7ca3f3953a4da65c9d4edf1a38222c18a4737c09b77b`，英文 DLL `219a5d3f084d648f04c793cc015948919b4c73b04c757429aeb9e9142e973559`，Alpha 词表 `6e46587d8029d8c9cf17b20d33983d051caa6e5e70a3da6573707d25400aae6b`。

## 6. 未完成与风险

完整的跨平台 backend 和通用字素簇编辑仍未实现。T4 和安装后性能仍缺，候选质量、许可与独立保留集条件见 [验收矩阵](../testing/product-acceptance-matrix.md)。

## 7. 下一阶段阻塞

当前 Windows 产品 P1 为正式脚本的 PowerShell 模块加载、TSF 焦点往返和候选就绪、跨进程部署锁。通过完整 CTest 后才可生成同一候选的正式收据、暂存清单、MSI 与 EXE。已安装环境的系统注册、Profile 激活、语言栏、跨宿主真实输入、敏感字段、实际 DPI/多屏、安装回滚与卸载还需负责人授权的隔离环境，状态 BLOCKED。下一轮唯一优先任务见 [接力](LOCAL-GBOARD-HANDOFF.md)。
