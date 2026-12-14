# ACCELERATED-PRODUCT-01B · 共享 Unicode 编辑与确定性自测

**UNICODE_CORE_AND_SELFTEST_PASS** · 2026-12-14 · 本地定向验证

`codex/accelerated-unicode-core` 的源码提交为 `a7e0ecbb59c1dc0907be182b19437856a09f70b3`。首次正常推送后，`git ls-remote` 读回了相同的完整 SHA。本报告随后单独提交。源码的直接父提交为共同基线 `3d04d16ecabc9db5642a7fc28894ce1ccb0e2701`。仅选择性采用 `2e3082cdd7239d8842173fde3c006260837fd5ce` 中的自测改进。

## 1. 环境与范围

- Windows x64，Visual Studio 2022 MSVC 19.44.35209.0，CMake 3.31.6-msvc6，Ninja 1.12.1，Python 3.14.3。Release，C++17，禁用扩展，MSVC 使用 `/permissive-`。
- Android NDK 25.1.8937393，Clang 14.0.6，目标 `arm64-v8a`、API 24。只做本地交叉编译与链接，未连接设备。
- 独立 worktree `D:\EpoGO-unicode` 已位于指定基线。到达时已有未提交的 Unicode 模块、构建接线、数据和生成脚本，保留、核验并在其上完成工作。构建、下载缓存、临时文件和原始测量放在该 worktree 的 `build/unicode/`、`build/unicode-android/`。未改动 `D:\EpoGO`、Android 开发线、发布门禁或语言状态。未合并、打标签或发布。
- `tests/windows/tsf_edit/test_host.cc:432,524–528` 的受控宿主使用 `HWND_MESSAGE`，创建文档不调用 `SetFocus`。使用真实 TSF 编辑会话，串行运行，无前台焦点测试。未运行真实应用、切换前台或安装输入法。

## 2. 文件清单

```text
.gitattributes
CMakeLists.txt
data/manifests/unicode-grapheme.sources.json
data/unicode/LICENSE.txt
engine/unicode/CMakeLists.txt
engine/unicode/boundary_map.cc
engine/unicode/boundary_map.h
engine/unicode/editing.cc
engine/unicode/editing.h
engine/unicode/grapheme_data.inc
tests/editor_reference_model/CMakeLists.txt
tests/editor_reference_model/main.cc
tests/editor_reference_model/replay.h
tests/unicode/CMakeLists.txt
tests/unicode/GraphemeBreakTest.txt
tests/unicode/main.cc
tests/unicode/omitted-write.replay
tests/unicode/reference.cc
tests/unicode/test_protocol.py
tests/unicode/tsf-omitted-write.replay
tests/unicode/verify_default.py
tools/generate_grapheme_data.py
docs/reports/ACCELERATED-PRODUCT-01B.md
```

## 3. 边界语义、依据和接入契约

### 既有实现与取舍

`engine/lexical_service/text.cc:25–65,248–267` 提供词法输入的 UTF-8 标量验证，带 4096 字节限制。`engine/candidates/candidate_contract.h:98–118` 和 `engine/backend_session/session.cc:95–135` 的候选覆盖 raw UTF-8 字节范围。`engine/backend/context_text.h:57–87` 切分预测用的词法单元。`platforms/windows/text/text_boundary_map.cc:77–121,142–185` 映射标量边界。以上各自保留原有职责。字素内部也可能有合法标量边界，例如 `e` 和 U+0301 之间。

`engine/languages/ja/romaji_composer.h:10–54`、`engine/languages/ko/two_set_composer.h:10–50` 的组合回退按输入步骤进行。`engine/languages/zh/phonetic_core.cc:713–721` 的独立组合器及 `engine/backend/backend_api.cc:320–381` 的 raw 回退按标量处理。`engine/languages/fr/french_core.cc:479–520,561–575` 有局部组合符规则与归一化。未将这些不同语义替换成宿主文档删除，也未用局部规则推断任意字素边界。`tests/reference_model/main.cc:189–308,365–420` 的日、韩模型继续独立运行。

### Unicode 来源与合规范围

使用 [Unicode 18.0.0 正式 UCD](https://www.unicode.org/Public/18.0.0/ucd/UCD.zip) 和 [UAX #29 rev. 49 §3.1.1](https://www.unicode.org/reports/tr29/tr29-49.html#Grapheme_Cluster_Boundary_Rules)。核对了归档 `ReadMe.txt` 的 final 声明、规范 HTML 第 45、53、78–79、105–110 行的版本与批准状态，以及第 1239–1372 行的规则。本版 GB9c 的左侧为 `InCB=Linker` 后跟零或多个 `InCB=Extend`，见第 1331–1334 行和 `tests/unicode/GraphemeBreakTest.txt:179–180`。

- `final-18.0-20260916` 解析为 [unicode-org/unicodetools e1521a0131d620999682a1f101252ad4b6024c7c](https://github.com/unicode-org/unicodetools/tree/e1521a0131d620999682a1f101252ad4b6024c7c/unicodetools/data/ucd/dev)。逐项核对 `auxiliary/GraphemeBreakProperty.txt`、`emoji/emoji-data.txt`、`DerivedCoreProperties.txt` 和 `auxiliary/GraphemeBreakTest.txt`。归档成员与固定提交副本逐字节相同，再从固定提交下载到独立缓存目录的文件也全部通过 SHA-256 校验。未作签名认证。
- UCD.zip 的 SHA-256 为 `7b3e555514060b92290d154f53655c5eb0fa62b16eb04c03434ff72d1a66a0d8`。规范、四个成员、生成表和许可的 SHA-256 见第三方数据清单 `data/manifests/unicode-grapheme.sources.json`。遵循仓库 `data/manifests/*.sources.json` 的数据登记方式，未编辑 `third_party/` 中的文件。没有新增第三方运行库。保留 [Unicode-3.0 许可](../../data/unicode/LICENSE.txt) 全文，分发编译后的数据时也需附带版权及许可通知。项目代码沿用 AGPL-3.0-only。
- 生成器仅在显式调用时读取本地文件。合并三组属性的变化点并生成只读区间表。`.gitattributes` 单独保留官方测试文件原始字节，包括注释中的尾随空格。常规构建和运行没有下载步骤。
- 实现默认扩展字素簇 GB1–GB999 所需规则，通过此版本官方 `GraphemeBreakTest.txt` 全部 853 个样本。未实现 UAX #29 的词边界、句边界或地域定制，没有完整 Unicode 合规声明。字素簇与屏幕列、字形和语言词法单元均须分开。

### 共享接口

`engine/unicode/boundary_map.h:11–47` 暴露严格双向编码转换和 `BoundaryMap`。`ToUtf16`、`ToUtf8Bytes` 只转换精确标量边界。`SelectionFromUtf8Bytes`、`SelectionToUtf8Bytes` 额外检查两个端点均为扩展字素簇边界。范围均为有序半开区间。`Previous`、`Next` 以 UTF-16 码元计数，输入必须是字素簇边界，返回相邻边界。越界、孤立代理项、非法 UTF-8、非法起点或无相邻簇均安全拒绝。不归一化、不修复、不吸附到附近边界，保留内嵌 NUL。

`engine/unicode/boundary_map.cc:48–78` 用有限后缀状态处理 RI 奇偶、图形字符加 Extend 和 ZWJ、Indic 连接符。固定版本属性表下建图随标量数线性增长，二分查表，查询为对数时间。映射只持有标量坐标及字素簇边界。`Snapshot` 持有同一版本的 UTF-16 文本副本，写提案重新检查拼接后的全部文本。代价随文档规模增长，避免裁剪上下文导致误判。

`engine/unicode/editing.h:10–61`、`engine/unicode/editing.cc:5–82` 定义锁内调用契约。

1. 适配器在拥有宿主编辑权限时提供完整文本、当前单选区、仅属于当前会话的组合范围、非零 generation 与 revision。`Snapshot::Capture` 拒绝无权限、失效身份、非法文本、越界选区、空组合范围和组合外选区。
2. 在同一锁内用当前 `HostView` 调用 `snapshot.Propose(live, command)`。文本、选区、组合所有权、身份或版本改变即拒绝。移动与单簇删除要求折叠选区。非空选区使用 `ReplaceSelection`，空替换表示删除整个选区。普通 `Insert` 和 `BeginComposition` 要求折叠选区。活动组合只接受更新、提交或取消。取消只移除本会话拥有的组合。若拼接使结果光标落入字素内部，或新组合范围跨入外部字素，拒绝该提案。
3. 无提案时零写入。纯选区提案没有 `splice`。适配器负责实际写入与确认，每次文本、选区、所有权变化或取消后推进 revision，重绑定推进 generation。丢弃旧快照和旧提案，包括文本恢复原样的情况。写入结果不确定时重新从宿主取状态，禁止自动重放或回滚。核心不持有宿主对象，也不会替宿主使已交付的提案自动失效。

**Windows** 可从 `platforms/windows/engine_bridge/engine_update.cc:87–129` 的 preedit 映射处复用同一文本的字节与码元转换。`platforms/windows/tsf_edit/edit_plan.cc:25–55,117–190` 的对象字符限制与原有计划构造、`edit_session.cc:184–253` 的身份和权限检查、`composition_writer.cc:159–244,746–854` 的锁内保护仍需保留。禁止用局部 token 窗口猜测完整上下文。本次仅在 `tests/editor_reference_model/main.cc:80–143` 及执行循环中对受控 TSF 文档进行真实读回核对。正式产品写入路径未切换。

**Android Native** 可通过 CMake `add_subdirectory` 引入 `engine/unicode` 并链接 `epocanva_unicode`，包含 `unicode/editing.h`。NDK `jni.h:827–834` 提供 `GetStringLength`、`GetStringChars` 和 `NewString`。按明确的 UTF-16 码元数复制到 `std::u16string`，释放 JNI 借用，检查有符号选区和返回的码元数可表示性。不要把 JNI Modified UTF-8 传给严格 UTF-8 解码器。由适配器核实宿主状态与组合所有权，拒绝不完整上下文或无法确认版本的写入。本次交付 C++17 源码接口，未变更 C ABI 或加入 JNI 桥。

运行时无网络或学习路径。Windows 普通 TSF DLL 的离线约束由架构和依赖审查保证，宿主进程没有额外的系统网络沙箱。Android 可通过不声明 `android.permission.INTERNET` 获得平台网络限制。本轮没有验收 Android 应用清单。敏感和未分类字段不得用于持久化或学习。测试生成器只接受数字操作与合成字素，报告不记录真实输入、宿主文本或字段名。

## 4. 实际命令和退出码

下列 Windows 命令在独立 worktree 根执行。机器本地 `build/unicode/dev.cmd` 仅初始化 VS x64 开发环境、CMake/Ninja 路径和 worktree 下的 `TEMP`、`TMP`，未提交。以下列出其实际调用的命令，在同等开发环境中可直接执行。每条最终命令退出码均为 0。

```sh
cmake -S . -B build/unicode -G Ninja -DCMAKE_BUILD_TYPE=Release -DEPOCANVA_BUILD_TESTS=ON
cmake --build build/unicode --parallel 4 --target epocanva_editor_reference_tests epocanva_unicode_tests epocanva_unicode_reference_tests epocanva_multilingual_composition_tests epocanva_reference_model_stress_tests epocanva_chinese_core_tests
ctest --test-dir build/unicode -j 1 -R unicode --no-tests=error --output-on-failure
ctest --test-dir build/unicode -j 1 -R editor.reference_model --no-tests=error --output-on-failure
ctest --test-dir build/unicode -j 1 -R chinese.core --no-tests=error --output-on-failure
ctest --test-dir build/unicode -j 1 -R composition.core --no-tests=error --output-on-failure
python -I -B tests/unicode/verify_default.py build/unicode
python -I -B tools/generate_grapheme_data.py build/unicode/u18-ucd/UCD.zip build/unicode/license/license.txt --check
git ls-remote https://github.com/unicode-org/unicodetools.git 'refs/tags/final-18.0-20260916*'
git diff --cached --check
git push -u origin HEAD:refs/heads/codex/accelerated-unicode-core
git ls-remote origin refs/heads/codex/accelerated-unicode-core
```

常规 `unicode.data.integrity` 只需已提交的文件。带归档的 `--check` 还会离线重建属性表。错误归档和错误许可各触发 `Unicode input SHA-256 mismatch`，两个进程都返回 1。

Android 使用 Git Bash，`ndk` 指向已安装的 NDK 根目录，`bin` 指向其中 `toolchains/llvm/prebuilt/windows-x86_64/bin`。以下命令均返回 0。NDK 自带 CMake 工具链产生旧版本兼容性弃用警告。

```sh
cmake -S . -B build/unicode-android -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$(cygpath -m "$ndk/build/cmake/android.toolchain.cmake")" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DEPOCANVA_BUILD_TESTS=OFF -DEPOCANVA_BUILD_TOOLS=OFF
cmake --build build/unicode-android --target epocanva_unicode
"$bin/clang++.exe" --target=aarch64-linux-android24 -std=c++17 -O2 -Wall -Wextra -pedantic -Iengine tests/unicode/main.cc build/unicode-android/engine/unicode/libepocanva_unicode.a -o build/unicode-android/unicode_tests
"$bin/clang++.exe" --target=aarch64-linux-android24 -std=c++17 -O2 -Wall -Wextra -pedantic -Iengine tests/unicode/reference.cc build/unicode-android/engine/unicode/libepocanva_unicode.a -o build/unicode-android/unicode_reference
"$bin/llvm-readelf.exe" -h build/unicode-android/unicode_tests build/unicode-android/unicode_reference
```

早期问题也保留记录。首次 Unicode CTest 返回 8，`check failed at source line 46`。手写预期遗漏 GB9 对前置拉丁字母和 U+094D 的连接，已分别测试文档起点和有前文的情形。第一次 Windows 模型构建返回 1，`C2001` 指向诊断字符串换行，已修正。一次含 `|` 的组合筛选输出 `No tests were found!!!`，未计入通过，随后分开运行并启用 `--no-tests=error`。一次打印 UCD 版权的 Python 命令因 GBK 返回 1，切换 `-X utf8` 后四项原文比对成功。

## 5. 实测结果与可回放证据

| 最终串行 CTest 组 | 通过 | 实测范围 |
| --- | ---: | --- |
| `unicode` | 7/7 | 官方 853 例、契约、独立差分、缩减器、数据完整性、两个进程协议 |
| `editor.reference_model` | 5/5 | 默认 TSF 压力、负控缩减、证据读入契约、预期失败、不可写报告 |
| `chinese.core` | 8/8 | 拼音、注音、切分、组合编辑、字节保护及负控 |
| `composition.core` | 8/8 | 日、韩组合，独立参考模型压力与负控 |

`tests/unicode/main.cc:52,223,246` 使用官方分隔标记、手写编码对照和独立宿主，覆盖 Latin、组合音标、Jamo、CJK、补充平面、肤色、旗帜、ZWJ、Indic、NUL、截断与过长编码、非法代理项、文档两端、取消和失效。长序列覆盖 100,000 个组合标记和 50,001 个 RI。`tests/unicode/reference.cc:30,135` 的独立模型持有手工标注的字素序列，UTF-8 与 UTF-16 预期来自编译器编码的独立字面量，逐操作核对。随机原子在拼接时保持分离，跨拼接重分簇由定向测试覆盖。

- 默认 `stress` 和独立 `unicode-differential` 均用 `0x5eed000000000001` 至 `0x5eed000000000005` 各 100,000 次。两组各 500,000 次，分别零差异。TSF 保留独立 2,000 次预热，未计入正式操作数。`tests/unicode/verify_default.py` 通过既有 Python 验证器重建全部五份 TSF 回放并逐字节比对。
- 共享差分中 93,938 次写入、335,050 次拒绝、71,012 次纯选区操作。峰值 21 个字素簇，合成文档限制为 256 个。`differential.json` SHA-256 为 `aa0d68fabf07f4d30dc45102df993846afcc9ffa3d27f25b689911aab13ecff3`。
- 最终 `editor-report.json` SHA-256 为 `e1b5ade8099a78207ea2efc8b14ce51d80cbc6c029c776d121a9029412e4067c`。每个 seed 采样 12 次，句柄均为 167 → 167，关闭后存活 store 和已订阅 sink 各为零。按 `tools/product/verify_stress_reference_model.py:171–190,198–246` 和既有 `resource-policy.json`，峰值工作集 16,650,240 字节、峰值私有内存 3,796,992 字节、收尾最大工作集增长 278,528 字节、私有增长 155,648 字节，均通过。各次运行的时间、内存及报告哈希可以变化。

### 自定义参数与失败证据

两套执行器共用 `tests/editor_reference_model/replay.h:52,170`。`--seed` 接受非零十进制或 `0x` 十六进制 64 位无符号数，`--ops` 需配合 seed，范围 1–100,000。`--replay`、自定义 seed、强制失败和自测模式互斥。单次执行协作时限 120 秒，缩减最多 30,000 毫秒和 256 次尝试，可用 `--reduce-ms` 和 `--reduce-attempts` 调低。缩减只保留同类差异，超时不算复现。每次成功后重新分块，完成单项移除检查或只余一项才能判定一步不可再缩减，无全局最小声明。耗尽时保留最后一次已验证失败，在 JSON 中标明 `exhausted`、`attempts`、`retained`。共用 `.reduced.replay`，防止连续复用一个报告名产生两份相互矛盾的缩减结果。原有 TSF `--self-test` 的负控文件与 v2 报告兼容性保留。

`tests/unicode/test_protocol.py` 在两套进程分别执行 `--seed 0x2a`、`--seed 42` 和 `--seed 43` 的 512 步生成。前两份逐字节相同，第三份不同，成功回放统计一致。每套 25 组非法参数、10 类畸形回放均返回 2，包括溢出、嵌入 NUL、过长行、100,001 项和输入输出重叠。错误中的合成隐私哨兵没有出现在报告或控制台。另取真实 `--seed 42 --ops 512` 的 TSF `custom` 报告，生成进程返回 0，`python -I -B tests/unicode/verify_default.py <临时构建目录>` 返回 1，`wrong stress measurements`。小样本不能冒充正式压力验收。

```sh
u=build/unicode/tests/unicode/epocanva_unicode_reference_tests.exe
w=build/unicode/tests/editor_reference_model/epocanva_editor_reference_tests.exe
e=build/unicode/evidence-final
mkdir -p "$e"
"$u" --force-fail --report "$e/unicode.json"
"$u" --replay tests/unicode/omitted-write.replay
"$w" --force-fail --report "$e/editor_reference_model.json"
"$w" --replay tests/unicode/tsf-omitted-write.replay
"$u" --force-fail --report "$e/unicode-limited.json" --reduce-attempts 1
"$w" --force-fail --report "$e/editor_reference_model-limited.json" --reduce-attempts 1
```

以上六个测试进程预期且实测均为 1。两个单操作文件各连续回放两次，均复现 `document`。移除漏写故障的对应操作返回 0。零毫秒内部预算、候选执行超时和不同失败类型由 `CheckReducer` 单独验证。

| 合成漏写故障 | 原始操作 → 保留操作 | 尝试次数 | 限制为 1 次后 | 保留样本 SHA-256 |
| --- | ---: | ---: | --- | --- |
| 共享模型，文件头 `epocanva-unicode-v1`，行 `15 0 0 0` | 16 → 1 | 4 | 8 项，`exhausted=true` | `7f45b70c608aadf6feff0884aecb7419598f9936be8eae734d925ffcf65165a8` |
| 受控 TSF，行 `6 0 0 0` | 14 → 1 | 3 | 7 项，`exhausted=true` | `6e3e5f387607e15b655627d9074ee3722b09aeac3b90ba72a54dd6fbcbdf68a6` |

## 6. 未覆盖项与风险

未覆盖语言特有词法边界、句子、双向视觉移动、屏幕列换算、任意截断上下文的安全推断或输入方案自身的预编辑转换。现有法语、中文 raw、日语及韩语组合逻辑未迁移。大文档写提案需要临时文本副本和重新建图，整篇逐键处理的性能尚未验收。协作超时不能中断已阻塞的同步宿主调用。当前内存策略测量来自受控 Windows 进程，不能外推到 Android 设备。

## 7. 后续接入条件

本任务范围内无未解除的构建或测试阻塞。生产接入前需分别验证宿主能提供充分上下文、编辑锁与生命周期，且敏感字段策略、失焦、外部选区变更和不确定写入均按平台契约处理。两份 ARM64 测试程序经 `llvm-readelf` 确认为 ELF64 AArch64，尚未在 Android 设备执行。未运行正式发布门禁、全仓 CI 或安装态跨应用验收。该结果不改变产品语言支持状态和发布结论。
