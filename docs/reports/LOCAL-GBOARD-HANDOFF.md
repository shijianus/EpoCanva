# Local Gboard R0/R1 接力

下一轮唯一优先任务是修复 Windows 产品 CTest 的引擎已就绪但输入绑定失败或卸载超时问题，使当前工作区正式构建收据能够签发。先从两轮都失败的 `sink_multilingual_prediction` 和 `sink_lease_lock` 入手。

1. 先核对 [本轮报告](LOCAL-GBOARD-R0-R1.md) 的分支、HEAD、变更和日志。产品收据绑定源码摘要，工作区改变后重新用正式构建入口生成证据。
2. 用同一 PowerShell 进程运行 CTest，将 `$env:GIT_CONFIG_COUNT` 清空，将 `$env:PSModulePath` 设为 `"$env:SystemRoot\System32\WindowsPowerShell\v1.0\Modules"`。四个发布策略用例已在这一路径复跑通过。按产品清单重跑失败项，保留退出码及无内容的生命周期计数。`sink_raw` 和 `sink_unload_contract` 在第二轮全量中通过。首次卸载 watchdog 证据位于 `build/local-gboard-product/product/run/sink-unload-contract/diagnostics/`。引擎已就绪但无绑定的分支应从 `ProductTextController::PumpNow` 到 observer 当次焦点采集和绑定结果逐段核查。
3. 若出现文本改写、重复或跨字段污染，将失败记录固定为可重播回归。仅使用合成内容和生成的数字回放。开发入口见 [自测契约](../testing/ai-selftest-contract.md)。

全量通过后依次验证严格暂存、包诊断和内部 MSI/EXE。在负责人明确授权隔离环境后，按 [产品验收矩阵](../testing/product-acceptance-matrix.md) 完成系统注册、激活、宿主输入、隐私、安装回滚及卸载。后续工程项包括 Rime 候选与当前页条目绑定、通用字素簇边界、Android 后端和独立质量集。
