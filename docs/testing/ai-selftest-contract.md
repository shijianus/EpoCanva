# AI self-test evidence contract

所有输入为固定夹具或固定 seed 的合成数据。测试意见、AI 审查和实际执行分开记录。
本轮入口与退出码见 [M1 收口报告](../reports/LOCAL-GBOARD-FIRST-PRODUCT.md)。

1. 正式 CTest/PowerShell 使用 `python -B tools/ci/preserve_git_environment.py --`。
   不删除、清空或打印 Git 配置来绕过环境问题。使用配置中实际 CMake/CTest 路径。
2. configure、build、inventory、CTest 各自保留完整命令和真实退出码。
   JUnit 使用绝对路径，逐名比对 inventory；失败、跳过、未运行或缺失 XML 都不是通过。
3. 固定五个 seed 的独立编辑参考模型保留 500000 个操作、数字 replay、失败缩减、
   省略写入变异、资源样本及关闭后 store/sink 计数。模型目前按 Unicode scalar 建模，
   实际文档/选区为 UTF-16 码元；它不是 grapheme-cluster 参考模型。
4. 新缺陷先在旧实现上取得失败，再用相同输入验证修复。每个有状态路径保持真正会失败的
   负控；不得增加时限、缩减搜索、降低断言或删测试取得绿色结果。
5. 本轮右边界重现使用 build 下的源覆盖，仅增加保存的四个合成负控，原 M1 writer 不变。
   原实现退出 8（测试程序退出 5），修复覆盖的完整编辑层退出 0、30/30。
   修复随后迁入实际源码，实际入口重建/运行也为 30/30；不能只交付覆盖构建。
6. C ABI、语言、Session、Unicode、observer/coordinator、worker 撤销、跨进程锁、候选 UI、
   设置和发布策略分别记录。Backend 已有 Session 用例，不因 Root 未重复注册就宣称未覆盖。
7. Windows 的真实宿主和至少 1800 秒交互 soak 仅在授权隔离环境运行。
   受控 text store、手动前台焦点测试和已安装宿主是三种不同证据。
8. 独立 agent 只读审查不等于红队或测试结果；标明其未运行的步骤。
   日志不得收集真实用户输入、字段名或私有应用内容。

旧工作区的 `--seed/--ops` 与 bounded replay/minimizer 扩展尚未迁入 M1，不能把其 CLI
示例当作当前 M1 的有效命令。不能整体复制旧 oracle 覆盖 M1 的选区/资源检查。
后续 Android InputConnection、Unicode grapheme fuzz 和合法模型输入 fuzz 必须有独立协议与负控。
Windows 离线由代码/依赖及构建审查保证；Android 应在最终 APK 省略 INTERNET 权限，当前无 APK。
