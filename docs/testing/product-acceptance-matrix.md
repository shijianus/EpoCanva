# First complete product acceptance matrix

本表不授予发布资格。2026-12-06 FIX-247 TASK C 当前状态为
**BLOCKED_TASK_A_AND_TASK_B_PREREQUISITES**。原始证据及退出码见
[FIX-247 核对报告](../reports/M1-FIX-247-FOCUS-RECOVERY.md)，新证据在
`build/fix247-task-c-20261206/`。2026-12-05 的
[M1 收口报告](../reports/LOCAL-GBOARD-FIRST-PRODUCT.md) 和
`build/m1-product/completion-20261205/` 仅作历史记录，不作为当前候选全量通过证据。

| FIX-247 门槛 | 当前核验结果 |
| --- | --- |
| 双失焦：启动期恢复、已绑定后恢复、旧候选/version/generation 拒绝 | 独立诊断 PASS，退出 0；原始日志和 SHA 已保留 |
| TASK A 17 项独立语言用例 | 7 PASS / 1 FAIL / 9 NOT_RUN；Japanese Romaji 原始退出 14，未达到 17/17 |
| TASK B 三轮完整 multilingual | 三轮均 NOT_RUN、退出码 null；前置预检退出 3，不是正式测试结果 |
| Binding Stress | 本轮 NOT_RUN；固定 50 cycle、内部 1800 秒、CTest 1860 秒，未改变正式定义 |
| READY_FOR_FULL_M1_ACCEPTANCE | 条件未满足，不授予此状态；还需 A、B、Stress 全部同身份原始证据 |
| 当前候选完整 268 项 M1 / verified 收据 | 本轮未执行 / 未生成；inventory 不等于测试通过 |
| 当前 MSI/EXE / 真实安装 | 未完成 / 尚未授权，须独立验收 |

| 能力 | 必需证据 | 当前状态 |
| --- | --- | --- |
| M1 构建和文本可靠性 | 当前代码的完整 inventory/JUnit；零丢字、重复、跨 Session 污染；原文路径持续可用 | 当前受 TASK A/B 前置失败阻断；历史受控测试和 267/268 不等于当前 M1 PASS，正式收据未签发 |
| 候选替换 | 相同编辑 cookie 内验证 UTF-16 码元选区、token 两侧与新鲜 generation；拒绝时零 SetText | 本轮已复现旧右边界遗漏，增加四个拒绝负控；见报告 |
| 故障写入 | uncertain-write 不重放、不回滚，保留 replacement terminal outcome | 复用 M1 修复；当前受控故障用例通过不等于宿主验收 |
| 通用 Unicode 编辑 | UTF-8 字节、UTF-16 码元、Unicode scalar、grapheme cluster 和屏幕坐标显式区分；UAX #29 官方合规集 | 通用 grapheme 编辑未实现，不将 scalar 随机模型冒充合规 |
| 学习 | 默认关闭；显式 consent、generation 撤销、worker、原子写、清除、恢复、迁移；敏感/Unknown 负控 | M1 已接授权路径，有受控验证；真实宿主及多账户待测 |
| English | en-US/en-GB、词形/拼写/切分/缩写/上下文/下一词、可撤销纠错及跨应用质量 | 有 en-US 工程后端；地区、完整功能、质量和宿主仍有缺口 |
| Chinese | 地区与方案逐项验收，连续输入、解码、标点、中英混输与候选选择 | zh-Hans-CN Pinyin/Zhuyin 有受控后端证据；其余见下表 |
| French | fr-FR/fr-CA、键盘、重音/缩合/词形/纠错、上下文及固定样本冷查询性能 | fr-FR Hunspell 路径已实现；fr-CA/完整语法和宿主未完成 |
| Spanish | es-ES/es-MX 真正解码、词形、纠错、频率/上下文与宿主 | 后端未实现 |
| Japanese | Romaji/Kana、Kana-to-Kanji、语法/未知词/部分确认及候选学习 | 有 Mozc 数据驱动解码；不是完整 Mozc，质量与宿主未完成 |
| Korean | 2-set/回退分解、词典、词尾/助词/分词、预测与触屏布局 | 有组合与词法预测；完整语言处理和 Android 未完成 |
| German | de-DE/QWERTZ、变音符、复合词/词形/名词大小写、纠错及上下文 | 后端未实现；英文 QWERTZ binding 不构成德语后端 |
| 质量 | 许可固定语料；Train/Dev/Test 隔离；Top-1/3/MRR、误改率、拼写、下一词、短语和混输 | Tier B 和绝对质量门槛未批准；合成 smoke 不授予质量 GO |
| 性能 | 候选 P50/95/99、加载、CPU/内存；授权真机 soak；Android 电量 | 有当前 French 134 样本；按需加载、宿主和设备测量未完成 |
| Windows 包 | 同提交正式收据、严格暂存、对应源码、MSI/EXE 和全部 SHA-256 | 构建链存在，当前正式包仍被门槛阻断 |
| 真实宿主 | Notepad、Win32、Chrome/Chromium、Edge、Word（实际安装时）；普通/多行/contenteditable/密码、焦点/撤销/选区 | 本轮未执行，不假定 Word 已安装 |
| 安装生命周期 | 安装、重复安装、升级、Repair、回滚、卸载、用户数据、多用户及文件/注册表清理 | 需要负责人授权的隔离环境；未执行 UAC 或系统注册 |
| Android | InputMethodService/InputConnection/JNI/NDK、原生键盘、APK、无 INTERNET、实机安装/切换/卸载 | 未实现；没有 APK |
| 隐私与离线 | 无原始输入日志；敏感与 Unknown 默认拒绝；无运行期网络调用 | 受控负控与代码审查不代替安装后宿主检查。Windows 是架构保证；Android 省略 INTERNET 才有平台限制 |
| 公测 | 当前源身份全部 CI/质量/包/宿主/许可/签名/产品范围批准 | 未批准，不公开上传或分发 |

| 中文身份 | 方案状态；所有方案的已安装宿主验收均未完成 |
| --- | --- |
| zh-Hans-CN | Pinyin、Zhuyin 为受控实现；double_pinyin absent；Wubi 未实现 |
| zh-Hant-TW | Zhuyin/Pinyin 为 unverified；Cangjie absent，无已验证地区绑定 |
| zh-Hant-HK | Cangjie absent、Zhuyin unverified，无已验证地区绑定 |
| yue-Hant-HK | Jyutping absent |

状态以 `locale_profile.cc`、`backend-bindings.json` 和真实验收为准。
简繁转换不能代替地区实现，资源文件或注册名称不能代替输入能力。
