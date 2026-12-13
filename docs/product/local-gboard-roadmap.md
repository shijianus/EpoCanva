# First complete Local Gboard product

2026-12-05 的任务顺序取代旧 R0/R1 接力顺序。完整产品包含 Windows TSF/MSI/EXE、
Android IME/JNI/APK、七种核心语言及中文各地区/输入方案；Windows M1 只是中间里程碑。
工程投入顺序调用 `engine/locale/language_tag.cc` 的 `LanguagePriority()`，不另建优先级表。

| 顺序 | 完成条件 | 当前状态 |
| --- | --- | --- |
| A 核对与保全 | fetch 后核对 HEAD，保存 tracked/index diff 与 untracked 副本，逐项比较旧改动 | 已完成；旧工作区保留，复用现有 M1 worktree |
| B/C M1 回归与修复 | 当前代码构建；Root Debug、Backend Release、完整 Product Release；inventory/JUnit/退出码相符，无失败/跳过 | 已补入并复验 token 右边界修复；产品全量只剩 real_focus 前台条件失败，详见本轮报告 |
| D 正式包 | 干净提交、正式收据、严格暂存、对应源码、helper、MSI、EXE、哈希与版本绑定 | 前台测试与干净提交门槛尚未满足，不复用旧包 |
| E 桌面和宿主 | 前台焦点 10/10；授权隔离环境内安装/升级/Repair/回滚/卸载、多用户、宿主输入和至少 1800 秒交互 soak | 未完成，不能用受控 TSF 结果替代 |
| F 通用编辑 | 同一可移植不可变快照/边界映射，Unicode 18.0 UAX #29 完整合规集、独立模型与宿主回归 | 尚未开始；标量边界和局部保护不算字素簇合规 |
| G/H 排序与语言 | 复用现有融合、AdaptiveRanker 与解码器；独立授权数据及冻结质量门槛；七语言和中文方案分别验收 | 有五语言后端，完整语言能力与质量均未完成 |
| I 学习与模型 | 复用 schema v3、实时字段 capability、可撤销 consent；神经模型主动启用、无模型回退、有界取消 | M1 consent 路径已实现且默认关闭；产品模型管理未完成 |
| J/K Android 与一致性 | 原生输入服务、真实 JNI/NDK、同一编辑/语言核心；APK 权限、模拟器、实机、跨平台协议回归 | 未实现，不创建空壳冒充交付 |
| L/M 体验与公测 | 完整可用 UI、安装恢复、合法数据/签名/保护 runner、Windows+Android 全部门禁与实际批准 | 未满足；Windows-only Beta 提案未获批准 |

每轮只推进当前未完成里程碑。唯一下一步由
[当前接力记录](../reports/LOCAL-GBOARD-HANDOFF.md) 指定；实测、资源存在、工程实现和发布批准分别记录。
Windows 普通宿主内 TSF DLL 的离线保证来自代码/依赖及构建审查，不能声称 OS 网络隔离。
Android 必须省略 INTERNET 权限并检查最终 APK；目前没有可据此验收的 APK。
