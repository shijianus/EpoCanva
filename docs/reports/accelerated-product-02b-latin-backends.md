# ACCELERATED-PRODUCT-02B · 西班牙语和德语离线后端

2026-12-15 · `LATIN_BACKENDS_PASS` · 分支 `codex/accelerated-latin-backends`

共同基线 `2a97a3dfef97dc72e11ecd988d0375cc5d658e49`。本报告对应的实现检查点为 `72242e064fe03812e0d9731e418e373913257ada`。独立工作树在该基线上已有未提交的本任务源码、资源锁和测试。此次保留并补全了这些改动，重新验证本地资源、编译和计分。报告提交的父节点为上述实现检查点。

| 语言 | 核心 | 统一会话 | 本机开发资源 | 产品安装态 |
| --- | --- | --- | --- | --- |
| es-ES | CORE_IMPLEMENTED | BACKEND_INTEGRATED | RESOURCES_STAGED | PRODUCT_ACCEPTANCE_NOT_RUN |
| de-DE | CORE_IMPLEMENTED | BACKEND_INTEGRATED | RESOURCES_STAGED | PRODUCT_ACCEPTANCE_NOT_RUN |

现有五语言正式清单、发布门禁、Android 权限、项目根许可证和 M1 分支均未更改。通过范围限于本文的开发配置和固定语料。未执行 Gboard 对标、安装或跨应用验收。

## 环境与复现入口

Windows x64，Visual Studio 2022，MSVC 19.44.35209，CMake 3.31.6-msvc6，Ninja 1.12.1，Python 3.14.3，Release，C++17，关闭语言扩展。`which cmake ninja python python3 git curl rg` 在普通 Git Bash 中找不到前两项。实际使用本机 VS 开发者环境自带的 CMake 和 Ninja，未安装软件或更改系统配置。共享静态库可单独构建。本轮只在 MSVC 下编译，未做 NDK 或其他编译器验证。

在仓库根目录使用 x64 Native Tools 命令提示符。下文命令中的 `./build/latin/dev.cmd` 是本机被忽略的环境包装器。在已初始化 VS 的终端中可省略该前缀。包装器为每次调用设置 `TEMP` 和 `TMP` 到 `build/latin/tmp`，在 INCLUDE 中加入 `build/latin/rime-include`，调用 `VsDevCmd.bat -no_logo -arch=x64 -host_arch=x64`，执行余下命令并透传退出码。

开发者如需准备输入，须显式、独立于配置和运行时取得。以下操作与本机已经执行的离线复现分开列出。

1. 复用 `data/manifests/backend-hunspell.sources.json` 的 Hunspell 源包。无缓存时可单独执行 `powershell.exe -NoProfile -File tools/backend/prepare_french.ps1 -Download -SkipDictionaryCheck`。无需安装 Hunspell。后端还依赖现有桥接层的 `rime_api.h`。本机将 `https://raw.githubusercontent.com/rime/librime/33e78140250125871856cdc5b42ddc6a5fcd3cd4/src/rime_api.h` 下载到新临时目录，SHA-256 为 `6eb5629162c44761e7b878f1b122f464de5c8685bd3cd5ac1e8519badc6d6424`，与本机使用的头文件逐字节一致。可按 `third_party/sources.lock.json` 准备同版本头文件。
2. 字典获取入口为 `python -I tools/latin/stage_dictionaries.py --bootstrap`。本机已经有固定归档，本轮使用 `--stage`。在有权使用词频数据的环境中，按 `data/latin/frequency.lock.json` 的每个 `languages[].source_url` 单独下载到新的空目录，核验各自的 `source_bytes` 和 `source_sha256` 后放入相应 `source_path`。只取两份经过处理的词频表，无需字幕原文。正常复现使用 `--generate`，无需刷新来源锁。
3. 依次执行下节的离线暂存、后端构建和 `ctest -R backend.latin`。全量回归另需现有日语测试输入。法语词典独立测试另需原法语清单的两个词典文件和声明。毫无资源的检出不含任何字典或模型。

## 接口与实现

`EPOCANVA_BACKEND_WITH_LATIN` 默认关闭。开启后 `engine/locale/locale_profile.cc:396-413` 追加两个已实现的 `latin` 方案。原有 13 个绑定保留。`engine/locale/language_tag.cc:232-244` 中的 `LanguagePriority()` 保持原样。候选契约范围覆盖既有的 ES 和 DE 编码，并拒绝错配的语言标记、模式和方案。

| profile | 语言 ABI | profile ID | 输入与输出 | 键盘 |
| --- | --- | --- | --- | --- |
| `es-ES-latin` | `ES = 6` | 14 | LATIN / OUTPUT_LATIN | NEUTRAL |
| `de-DE-latin` | `DE = 7` | 15 | LATIN / OUTPUT_LATIN | GERMAN_QWERTZ |

- 复用主 ABI v1 和 profile ABI v2，无布局变化。`model_path` 指向 `frequency.tsv`，`conversion_path` 指向 `dictionary.aff`，`auxiliary_path` 指向 `dictionary.dic`。分别提供对应的 SHA-256 和本地绝对路径。`variant_id` 用 `es-ES` 或 `de-DE`。`tests/latin_backend/main.cc:64-201` 是可执行调用示例，涵盖 `epocanva_backend_open_profiles`、`epocanva_backend_profile_session_open`、输入、查询、读取、显式选择、复制提交和确认。旧的 `epocanva_backend_open` 仍保留单次最多五个资源的约束，本轮实测入口为 profile API。
- `engine/backend/latin_resources.cmake` 以开发清单校验两份来源锁，生成编译期字节数与哈希。`engine/backend/backend_api.cc:598-663` 校验语言、文件身份和本地文件，复用 `engine/backend/local_resource.h:19-66` 及 `engine/french_dictionary/dictionary.cc:451-496` 的本机 Hunspell 校验和原生拼写查询。即便调用者连同哈希一起替换为另一语言的完整资源，也无法加载。独立 C++ `Backend::Create` 的调用者负责执行同等来源校验并提供真实的 `Spell` 回调。它本身只检查格式和边界。
- `engine/languages/latin/text.cc:14-125` 对 ES/DE 字母做有限的规范组合、大小写和搜索投影。支持 á é í ó ú ñ ü ä ö ß 和大写形式，德语全大写输出采用 SS。保留首部 ¿ 或 ¡ 和单个结尾标点。UTF-8 非法序列拒绝，原文候选保持原字节。预编辑可显示合成形式，替换范围以原输入 UTF-8 字节计，光标以预编辑 UTF-8 字节计。超出词法范围的有效输入仍可原文提交。没有引入第二套通用 Unicode 引擎。
- `engine/languages/latin/backend.cc:165-259` 将可解析的真实一元计数装入 `prediction::Model::FromRecords`，以完整小写词形及语言计算稳定词 ID。去重音搜索键只参与检索。词典词干、语料词形和原生词缀检查互补。词典独有形态及德语同形动词的名词候选可用文本身份，避免错误学习。`essen` 与 `Essen` 有独立检查。
- `engine/languages/latin/backend.cc:261-365` 先检索同键，再按计数检索前缀。复用 `engine/lexical_service/ranked_index.h` 和英语 `engine/keyboard/edit_cost.h` 的带键盘代价 OSA 递推。通过平铺 trie、半径 2 的带状搜索和有界有序菜单控制开销。每键最多取 128 个前缀行，编辑搜索仅覆盖折叠后 4 至 32 个 UTF-8 字节，查询最多 250000 个搜索状态。预算耗尽通过 `search_complete` 报告。查询不扫描整本词典。每次查询预计算键盘代价，不缓存用户输入。只有纠错最高可能得分也无法进入菜单时才因菜单已满跳过纠错。
- 西语附加检查使用原生词缀规则恢复索引外的单个缺失变音符号，例如由 `viajar/R...` 和 `SFX R ar ábamos ar` 识别 `viajábamos`。实测来源为暂存的 `es-ES/dictionary.dic:55872` 和 `dictionary.aff:298`。字典没收录的同键西语重音形式也可能来自实测词频，禁止词除外。德语使用真实 QWERTZ 代价和名词大小写，原生复合词许可规则见 `de-DE/dictionary.aff:540-577`。3 个测试复合词均返回 Hunspell 的复合词标记。
- `engine/backend/backend_api.cc:1111-1141,1255-1322` 把建议交给既有候选校验、Fusion 和发布流程。`engine/fusion/fusion_policy.cc:121-139` 保留 ES/DE 大小写区别。`engine/backend_session/session.cc:95-162,197-268` 实施上下文和隐私检查、候选失效及主机确认。普通输入不构成偏好。测试默认关闭学习，不配置持久化目录。未新增模型下载、网络请求或用户文本日志。Windows 普通 TSF DLL 的离线约束依靠代码架构及审查，宿主进程没有 OS 级断网保证。Android 由省略 `android.permission.INTERNET` 提供平台限制，本轮未更改应用，也未做 Android 安装验证。

## 来源、许可与确定性

开发依赖入口为 `data/manifests/backend-latin.sources.json`，遵循既有 `backend-*.sources.json` 数据清单机制，不编辑 `third_party/` 的上游文件。逐文件 SHA-256、字节数、来源和通知见 `data/latin/dictionaries.lock.json` 与 `frequency.lock.json`。两轮重建的本地 `build/latin/resources/manifest.json` 均为 `26699d42324dbb22829891eb8392dce9256b6f3a1956eebfd792747c2d9dfe6c`。它记录六个文件各自的版本、字节数、摘要和许可。生产运行时只使用编译期锁和本地资源，无需执行暂存脚本。

| 输入 | 固定版本 | 下载文件 SHA-256 |
| --- | --- | --- |
| dictionary-es | 4.0.0，RLA-ES 2.8 | `b46986527b23ff1a578d601db7f1e6dc80cc36b728fdcb6044b5212e12e202d5` |
| dictionary-de | 3.0.0，igerman98 20161207 | `50b5640b33c276a49cc15f426f2d31ee5faf397f4a27e92b1678e77f43f8d14a` |
| FrequencyWords es_50k | 2018 | `dcff3ad4316192f4dc4ff7d26e637c6ff314ef1ca0f3f720c5649018a71056c0` |
| FrequencyWords de_50k | 2018 | `d9e50546fd7e8b6fe6542a2b33c51d1331092b2a3916ec09f80d97856068705b` |

- 两套 npm 归档均核验字节数、SHA-256、SHA-512 integrity 和选取成员。缓存的 [wooorm/dictionaries 固定提交](https://github.com/wooorm/dictionaries/tree/a7c018ca64fcb125cabbd5e4ab120b146b2fa0e8/dictionaries) 对应的 6 个 aff、dic、license 文件与锁一致。发布前后的 package 版本差异见 `data/latin/DICTIONARIES.txt:36-42`。没有验证发布者签名。保留上游原始许可选择，本机暂存两套数据均选择 GPLv3，依据 `dictionary-es-4.0.0.txt:34-37` 和 `dictionary-de-3.0.0.txt:2-15`。当前未能证明规范化字典包含完整首选修改源。德语 dic 第 12-14 行特别提到 igerman98 的生成过程。
- [FrequencyWords README 第 9、24-26 行](https://github.com/hermitdave/FrequencyWords/blob/525f9b560de45753a5ea01069454e72e9aa541c6/README.md) 声明内容使用 CC BY-SA 4.0。已核验两份源文件与缓存的固定 Git blob。保留 Hermit Dave 署名、[OpenSubtitles](http://www.opensubtitles.org/) 链接和 P. Lison、J. Tiedemann 的 LREC 2016 引用，见 `data/latin/frequency.NOTICE.txt`。[OPUS 来源页](https://opus.nlpl.eu/legacy/OpenSubtitles2018.php) 的 Disclaimer 声明其不拥有底层文本。许可全文见 `data/latin/licenses/CC-BY-SA-4.0.txt:226-308`。外部再分发前仍需厘清底层权利及相同方式共享要求。
- 生成器只接受严格 NFC UTF-8、无 BOM、LF、唯一词、正整数和非增计数。逐行将空格分隔换成 TAB，保留词面、计数和并列顺序。两种语言各 50000 行。运行时支持的词法子集产生 49648 / 49659 个有频次词项。未复制上游生成器。既有 Hunspell 引擎固定于 `7d725f1929a4189a3b8188649af6a6b3e302f469`，其 LGPL 和静态链接再链接义务沿用 `backend-hunspell.sources.json:15-18`。AGPL-3.0-only 仅适用于项目自有代码。原始归档、字典、词表及派生模型均未入库。

## 真实测试与测量

三套 UTF-8 测试数据均为项目编写的固定输入、目标与类别，没有由候选菜单生成目标，也没有作为模型输入。每种语言有 36 条契约用例、48 条回归用例和 40 条新增独立用例。早期文件 `holdout.txt` 有 7 条输入与契约集重叠，因此仅用作回归。新 `independent.txt` 在首次模型计分前用独立 Python 校验器排除了与两组旧输入或目标折叠键重复的项目，并修正了 4 条标注错误。每语言覆盖 8 个前缀、10 个单编辑、10 个双编辑、8 个变音和 4 个大小写案例。这里的独立性针对评测输入与目标的构造。没有从词频表或词典删除目标词。样本量不足以推断真实用户的总体命中率。

| 文件 | SHA-256 |
| --- | --- |
| `tests/latin_backend/cases.tsv` | `1b9e8ba11b63276aa4f20400fb8aab38b38de8a977d943e9472d6eeeb528c2d1` |
| `tests/latin_backend/holdout.txt` | `90ab1de8b8dfc764ed3f23b69b6dda59aeada3eab7b10b7a954a3f5e14db61f3` |
| `tests/latin_backend/independent.txt` | `1ed5e3b04e0534d1b2a941a6f0f155f1a18fa3af95210b6721a33ea6e9616d15` |

| 数据组 | 含原文 Top-1 / Top-3 | 去原文且目标有变化 Top-1 / Top-3 |
| --- | --- | --- |
| ES 契约 | 8/36 · 36/36 | 28/28 · 28/28 |
| DE 契约 | 10/36 · 35/36 | 20/26 · 26/26 |
| ES 回归 | 8/48 · 48/48 | 37/40 · 40/40 |
| DE 回归 | 8/48 · 48/48 | 38/40 · 40/40 |
| ES 独立 | 0/40 · 37/40 | 35/40 (87.5%) · 38/40 (95%) |
| DE 独立 | 0/40 · 40/40 | 37/40 (92.5%) · 40/40 (100%) |

统一契约第一行固定为 RAW。独立集全部要求改变输入，因此完整菜单的 Top-1 均为零。西语独立集第 3 条前缀和第 13 条单编辑未进前三条建议。命中后执行显式选择、读取和 ACK。大小菜单前三行在 248 条固定输入上相同。直接原生校验覆盖 16 个西语和 18 个德语正确词、词形及复合词。负控覆盖错误资源身份、另一语言的整套合法文件、缺失和等字节数损坏、非法 UTF-8、敏感或未分类字段、上下文代际变化、跨会话选择、旧菜单重放、退格、取消、提前和重复确认、极小预算、保护文本及下一词请求。详情见 `tests/latin_backend/main.cc:226-550`。

| 指标 | es-ES | de-DE |
| --- | ---: | ---: |
| 字典和规则合计，字节 | 873337 | 1137393 |
| 词频模型文件，字节 | 658626 | 662497 |
| 打开 profile 资源，ms | 515.597 | 594.624 |
| 首次查询，ms | 0.9240 | 1.3617 |
| 热查询 P50 / P95 / P99，ms | 0.6762 / 1.2571 / 1.5155 | 0.7650 / 1.3058 / 1.6141 |
| 进程初始 / 首次查询后工作集，字节 | 6053888 / 57761792 | 6049792 / 61784064 |
| 进程峰值工作集，字节 | 64053248 | 69238784 |

每语言独立进程。加载包含文件验证、Hunspell、模型和索引构造。首次查询使用本语言契约集第 11 条。没有清 OS 文件缓存。热测量在质量测试之后再预热 20 次，以 124 条各 6 遍、每语言 744 次统计最近秩分位数。计时包括设置输入、查询、读取 profile 快照和逐条读取最多十个候选，不含提交或平台绘制。进程峰值在释放 ABI 实例后单独构造直接词典测试之前采样，含进程和测试开销。初次德语 P99 达 16.3335 ms，原门槛 P95 8 ms、P99 16 ms 未变。分项测量显示慢例中原生复合词检查占 17.7006 / 17.7304 ms。对超过 12 个折叠 UTF-8 字节且没有首字母大写词典项的德语前缀，最多额外向前补 4 个折叠 UTF-8 字节。保留精确检查、索引名词和两编辑检索。加上键位代价预计算后通过。独立集计数下限是本轮新增的回归检查，不修改五语言的正式策略。

## 命令与退出码

在任务工作树执行。以下成功命令均为退出码 0。省略日志重定向的行与实际执行的工具参数相同。

```sh
powershell.exe -NoProfile -File tools/backend/prepare_french.ps1
python -I tools/latin/stage_dictionaries.py --stage
python -I tools/latin/stage_frequency.py --generate --refresh-lock
python -I tools/latin/stage_frequency.py --generate
python -I tools/latin/stage_frequency.py --verify
python -I tools/latin/stage_manifest.py --write
python -I tools/latin/stage_manifest.py
python -I tests/latin_backend/check_cases.py
./build/latin/dev.cmd cmake -S engine/languages/latin -B build/latin/core-final -G Ninja -DCMAKE_BUILD_TYPE=Release
./build/latin/dev.cmd cmake --build build/latin/core-final --parallel 6
./build/latin/dev.cmd cmake -S . -B build/latin/default -G Ninja -DCMAKE_BUILD_TYPE=Release
./build/latin/dev.cmd cmake --build build/latin/default --parallel 6
./build/latin/dev.cmd ctest --test-dir build/latin/default --output-on-failure
./build/latin/dev.cmd cmake -S tests/french_dictionary -B build/latin/fr-tests -G Ninja -DCMAKE_BUILD_TYPE=Release
./build/latin/dev.cmd cmake --build build/latin/fr-tests --parallel 6
./build/latin/dev.cmd ctest --test-dir build/latin/fr-tests --output-on-failure
./build/latin/dev.cmd cmake -S build/latin/dual-src -B build/latin/dual -G Ninja -DCMAKE_BUILD_TYPE=Release -DEPOCANVA_BACKEND_WITH_LATIN=ON -DEPOCANVA_BACKEND_WITH_FRENCH_DICTIONARY=ON
./build/latin/dev.cmd cmake --build build/latin/dual --parallel 6
./build/latin/dev.cmd ctest --test-dir build/latin/dual --output-on-failure
git diff --cached --check
git commit -m "feat(backend): integrate pinned offline Spanish and German Latin profiles"
./build/latin/dev.cmd cmake -S tools/backend -B build/latin/acceptance -G Ninja -DCMAKE_BUILD_TYPE=Release -DEPOCANVA_BACKEND_WITH_LATIN=ON
./build/latin/dev.cmd cmake --build build/latin/acceptance --parallel 6
./build/latin/dev.cmd ctest --test-dir build/latin/acceptance -R backend.latin -V
./build/latin/dev.cmd ctest --test-dir build/latin/acceptance -V > build/latin/acceptance-final.log
```

| 范围 | 结果 | 时间 |
| --- | --- | ---: |
| 默认根工程 | 115/115 | 340.85 s |
| 启用 Latin 的 tools/backend | 47/47，含 Latin 7/7 | 39.15 s |
| 单独法语 Hunspell | 16/16 | 27.44 s |
| 双选项本地组合构建 | 23/23 | 47.23 s |

双选项测试使用被忽略的临时 CMake 父工程 `build/latin/dual-src`，C/C++、C++17、无扩展、MultiThreaded CRT、`enable_testing()`。依次将仓库的 `engine/backend`、`tests/latin_backend`、`tests/french_dictionary` 用 `add_subdirectory` 加入同一个构建。此项只验证两组选项共存和两套测试，没有执行完整五语言 Rime 产品 profile 套件。各表中的测试存在重叠，未累加总数。

开发中失败及修复记录如下。

- `./build/latin/dev.cmd cmake --build build/latin/verify --parallel 6` 初次退出 1，独立评测程序有 6 个未解析链接符号。补全可选库后重建退出 0。
- `./build/latin/dev.cmd ctest --test-dir build/latin/verify -R backend.latin -V` 初次退出 8，德语 P99 超限。后续复测也遇到同项超限。上述有界优化后通过。一次使用 `-R 'backend.latin.(es-ES|de-DE)'` 的包装器调用被 cmd 解析为管道，退出 255，改用 `-R backend.latin...-..` 进行两语诊断。
- `python -I tests/latin_backend/check_cases.py` 首次退出 1，指出第 19、44、68、73 行标注有误。修正后退出 0，再执行首次独立评测。
- `./build/latin/dev.cmd ctest --test-dir build/latin/acceptance -V` 首次退出 8，45/46，`japanese.decoder.real_dictionary` 报 `decoder_load_status=path-rejected`。此工作树缺 `build/backend-japanese-data/lexicon.bin`。从已有本机缓存核验后复制到独立构建树，73919277 字节，SHA-256 `e0308bb1e09e33915a40ca487ca3c27081d9564876f655a23fb332e2d6b3d011`。单测重跑 `./build/latin/dev.cmd ctest --test-dir build/latin/acceptance -R japanese.decoder.real_dictionary --output-on-failure` 退出 0。之后加入清单测试，最终 47/47。法语回归输入也从本机只读缓存按既有锁校验后准备，`prepare_french.ps1` 核验了原生文件、通知和 956 个 Hunspell 归档文件。

## 未完成项与发布阻塞

公开可追溯的一元表不含词序，不能据此训练可靠上下文模型。`NEXT_WORD` 和 `NEXT_UNIT` 对空输入明确返回 unavailable。未引入神经模型、短语语料、缩写或全文改写。未覆盖完整 Unicode NFC、任意多个附加符号、所有名词歧义、德语复合词自由生成或完整变位枚举。当前命中率与耗时仅适用于本地测试集。加载数百毫秒，尚未测量安装态首次唤起成本。发布前需解决资源再分发及对应源、安装包资源接入、正式质量策略和安装态跨应用验收。本次未合并 M1。

## 交付文件

```text
.gitattributes
data/latin/DICTIONARIES.txt
data/latin/dictionaries.lock.json
data/latin/frequency.NOTICE.txt
data/latin/frequency.lock.json
data/latin/licenses/CC-BY-SA-4.0.txt
data/latin/licenses/GPL-2.0.txt
data/latin/licenses/GPL-3.0.txt
data/latin/licenses/dictionary-de-3.0.0.txt
data/latin/licenses/dictionary-es-4.0.0.txt
data/manifests/backend-latin.sources.json
docs/reports/accelerated-product-02b-latin-backends.md
engine/backend/CMakeLists.txt
engine/backend/backend_api.cc
engine/backend/latin_resources.cmake
engine/candidates/candidate_contract.cc
engine/candidates/candidate_contract.h
engine/include/epocanva_backend.h
engine/keyboard/edit_cost.h
engine/languages/en/language_support.cc
engine/languages/latin/CMakeLists.txt
engine/languages/latin/backend.cc
engine/languages/latin/backend.h
engine/languages/latin/text.cc
engine/languages/latin/text.h
engine/lexical_service/lexical_service.cc
engine/lexical_service/ranked_index.h
engine/locale/CMakeLists.txt
engine/locale/backend_abi_values.h
engine/locale/backend_manifest.cc
engine/locale/language_tag.h
engine/locale/locale_profile.cc
engine/locale/locale_profile.h
tests/candidate_contract/main.cc
tests/candidate_evaluation/CMakeLists.txt
tests/latin_backend/CMakeLists.txt
tests/latin_backend/cases.tsv
tests/latin_backend/check_cases.py
tests/latin_backend/holdout.txt
tests/latin_backend/independent.txt
tests/latin_backend/main.cc
tools/backend/CMakeLists.txt
tools/latin/stage_dictionaries.py
tools/latin/stage_frequency.py
tools/latin/stage_manifest.py
```
