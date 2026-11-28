# Windows M1：五分钟真机验收

本清单尚未执行。先完成前台验证并生成当前干净 SHA 的安装包；下面是预定输出路径，
不是“文件已生成”的声明。内部无签名包与公开签名发行分开处理。

1. **安装（约 1 分钟）**：保存应用中的文档，在前台 PowerShell 执行：

   ```powershell
   $p = Start-Process msiexec.exe -ArgumentList '/i "D:\EpoGO\build\m1-product\installer\EpoCanva-0.2.6-w3b-x64.msi" /passive /norestart /L*v "D:\EpoGO\build\m1-product\install.log"' -Wait -PassThru; $p.ExitCode
   ```

   由你确认 Windows 提权提示。0 为成功，3010 为需要重启。也可双击同目录
   `EpoCanva-0.2.6-w3b-x64-setup.exe`。两个安装器选择一个即可。

2. **启用（约 30 秒）**：打开 Windows 设置 → 时间和语言 → 语言和区域 →
   English (United States) → 语言选项 → 键盘，确认 EpoCanva；若未列出，点添加键盘。
   本机未添加英语时先添加 English (United States)。通过任务栏输入法菜单或
   Win+Space 选择 EpoCanva。产品注册在 en-US 下；中/英/法是 EpoCanva 设置中的配置。
   若列表尚未刷新，关闭并重新打开输入应用；必要时注销再登录。

3. **记事本（约 1 分钟）**：启动 `%ProgramFiles%\EpoCanva\EpoCanva.exe`，选择英文配置并保存，
   重开记事本。输入 `hel` 并选择 hello；输入 `have a gm` 检查缩写候选；在设置开启拼写、
   形态选项后检查拼写/词形候选。输入 `A😀中B`，选中 `😀中` 后输入并确认 `hello`，
   应只替换选区。撤销应恢复原文本且 emoji 不破损。再次选中片段开始组合，按 Esc 取消，
   不应出现残留组合或越界删除；宿主 Undo 负责恢复被替换的原文。

4. **中/法与焦点（约 1 分钟）**：EpoCanva 设置选择简体拼音并保存，重开测试应用；
   输入 `nihao` 选择“你好”。切法文配置并重开，输入 `francais`、`ecol`、`cafe`，
   检查含重音候选；连续输入新前缀，观察是否有明显停顿。设置更改在下次引擎启动生效。
   来回切换记事本、浏览器本地空白文本框及 Word 空白文档，分别输入上述短句与选区替换；
   候选不得夺走编辑焦点，切回窗口后能继续输入。Word 未安装则明确记录“未测”。

5. **默认隐私与清理（约 30 秒）**：默认本地学习复选框应关闭。在设置显式开启后重启
   输入应用、选择候选，再点击“Clear local learning data”；复选框应关闭，后续输入
   不得重新创建学习记录。密码框只验证无学习，勿使用真实密码。

6. **诊断和卸载（约 1 分钟）**：先运行诊断并保留报告：

   ```powershell
   Start-Process "$env:ProgramFiles\EpoCanva\EpoCanva.exe" -ArgumentList '--diagnose "D:\EpoGO\build\m1-product\installed-diagnose.txt"' -Wait
   ```

   检查报告内版本/commit 与安装包 manifest 一致、package ready、TSF 注册态为 yes。
   切回系统输入法、关闭所有测试应用，再卸载：

   ```powershell
   $p = Start-Process msiexec.exe -ArgumentList '/x "D:\EpoGO\build\m1-product\installer\EpoCanva-0.2.6-w3b-x64.msi" /passive /norestart /L*v "D:\EpoGO\build\m1-product\uninstall.log"' -Wait -PassThru; $p.ExitCode
   ```

   确认输入法列表移除 EpoCanva、Program Files 产品文件已移除。用户设置目录
   `%LOCALAPPDATA%\EpoCanva` 可能为保留设置而存在；若希望彻底删除，先检查其中内容，
   再由你删除该产品专用目录。学习记录应在上一步已显式清除。

记录各应用实际通过/失败、安装/卸载退出码及诊断 commit；不要把受控 TSF 测试代替这份
真机记录。Windows 普通 TSF DLL 的离线保证来自代码/依赖无网络调用及构建检查，不能
声称 OS 网络沙箱。Android（本轮延后）可通过不声明 INTERNET 权限获得平台强制限制。
