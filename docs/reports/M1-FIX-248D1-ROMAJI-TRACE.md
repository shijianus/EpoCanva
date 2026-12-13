# M1 FIX-248D1 — Japanese Romaji 事件级焦点及绑定诊断

状态：**TRACE_BUILD_PASS**。根因仍为 **ROOT_CAUSE_NOT_PROVEN**。
本轮仅构建和静态核验，没有执行 Japanese Romaji 或其他测试。

## 1. 工作区与证据

实际工作树 `D:/EpoGO`，分支 `codex/windows-usable-m1`，HEAD
`df2144af0218fa79f5fa68904bd0be77fd000590`，均与任务书一致。
入口 Runtime SHA 为 `66268d34072686c8b3ee20c2a663a138e7c8dbd7d85d1b066a2ebe3aaa410f82`。
Windows 10.0.26300 x64、PowerShell 5.1.26100.9818、Python 3.14.3、VS 2022 x64 Release，
C++17 / conformance mode；CMake 复用现有 cache 指定的工具，没有安装软件或修改系统配置。
入口、构建前后进程核验均未发现活动的 EpoCanva、CTest、CMake、MSBuild、cl、link。
会话默认 OneDrive 工作树没有写入。

本轮唯一证据批次（以下称 E）：

```text
build/m1-fix-248/248d1/trace-build-20261207T001152358073Z-cc3c3fc0/
```

入口所有源码文件摘要、原 dirty diff、已有修改副本和旧测试二进制副本均保存在 E。
`protected-evidence-before.json` 保护 FIX-247、248A/B/C 和当前 CTest 历史共 **3,004** 个文件。
原始 Romaji 失败仍为退出 **14**，stdout SHA 为
`ab5e6c32dfcb1338f7aee5b5576252e2a48f1c3a5f2de32252b2829000f9d378`。
最新 B 的三次退出 0 保留原身份，不能当成本轮运行结果。

## 2. 修改文件与设计

本轮仓库增量仅有：

- `tests/windows/tsf_product/product_sink_tests.cc`：测试专用事件追踪及阶段/清理钩子。
- `docs/reports/M1-FIX-248D1-ROMAJI-TRACE.md`：本检查点。
- `docs/reports/LOCAL-GBOARD-HANDOFF.md`：追加当前接力状态，保留旧检查点。

仅在现有 profile 4、`ja romaji`、固定 `nihon`、无预置文本夹具启用。
追踪采用 512 条固定容量缓冲区，按变化缓存；超时输出完整保留轨迹，覆盖时报告 overwritten 数，
不声称保留了被覆盖的事件。正常轮询不逐次输出新日志。沿用 A–G 断言和受控宿主回读。

产品 Observer 只有单一 listener（`context_observer.h:140`、`:287`、`:293`），不能替换以接诊断。
因此复用既有 seam 的 loss reason/计数，独立订阅真实 `ITfThreadMgrEventSink` 和
`ITfThreadFocusSink`，仅观察当前测试 STA 的 HWND `WM_SETFOCUS/WM_KILLFOCUS`，原参数转发原 WndProc。
没有采用异步 WinEvent hook，也没有扩展共享 Observer、测试 seam、Decoder 或 Fusion。

回调记录 QPC 单调时钟、接收序号、线程、HWND、通知参数的 DM/Context canonical identity。
回调不查 seam，避免 select/query 导出持非递归 mutex 时重入。
在已有 `PumpSlice` 返回后及阶段边界，顺次读取 binding generation、binding invalidation/loss reason、
host revision/submitted revision、work identity、候选版本/identity/caret。
查询状态分别保存，无效查询的零值不代表真实解绑；caret/token/input 的大小和偏移注明 UTF-16 code units。

每条回调引用明确标为 cached 的最近状态样本；状态读数附独立 sample begin/end QPC。
receipt_seq 仅为本 recorder 的记录接收顺序，源事件发生时间 unavailable；独立 TSF sink 与产品
Observer 的回调先后 unknown，snapshot delta 不能冒充 Observer 原始事件，分次查询不是原子快照。
覆盖从 **BeginCase 返回后**开始，不声称观测到 BeginCase 内的初始关联和激活。

阶段区分 readiness、input、candidate-wait、candidate-stability-wait、explicit-selection 和
EndCase-cleanup。清理阶段在恢复 AssociateFocus **之前**切换；宿主释放前显式 Unadvise 并恢复 WndProc，
不跨宿主生命周期保留 DM/Context 引用。回调不恢复焦点、不触发编辑、不提交工作或重用旧绑定。
原 readiness 恢复路径保持原样，不能将其当成本轮新增观察动作。
新 trace 只记录数值元数据，不读取其他应用文本、窗口标题或真实用户输入。

## 3. 构建身份与实际退出码

构建前后源码身份一致。最终 Runtime SHA：
`3c5b599fa97ba8e44422620c1c0e34cbdb0b47604751d22902193d27fb24a3f6`。

| 产物 | 最终 SHA-256 |
| --- | --- |
| 新测试 EXE | `4e4935fca1dec7edf41368b9441d3851c149a5ec9d29efa2783f8e9eb9c3c286` |
| direct-sink 测试 DLL，未变 | `8e1717a021f9f45ad11944b8b225ec5d4fcb470b1926fb6768ac9720a21253e7` |
| 正式产品 DLL，未变 | `c012dba39827aae3859c8cd711a268c06120fa3a97271b5353da9a73c6afac35` |

精确 argv、cwd、stdout/stderr、UTC 和真实退出码见 E 的 `*-command.json`。

```text
python -I E/scripts/capture.py entry
python -I E/scripts/build_trace.py
python -I E/scripts/verify_trace.py static
python -I E/scripts/verify_trace.py delivery
```

这里 E 是上述批次的绝对路径缩写；static/delivery 经采集包装器启动，完整展开命令另存 JSON。
定向构建的实际命令为：

```text
"C:/Program Files/Microsoft Visual Studio/2022/Professional/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe" --build D:/EpoGO/build/m1-product --config Release --target epocanva_product_sink_tests --parallel 8 -- /p:BuildProjectReferences=false /nr:false
```

入口采集、定向构建及 static 静态核验均退出 **0**；构建日志仅有 `product_sink_tests.cc` 编译和测试 EXE 链接。
交付后的 delivery 核验真实退出码及逐项结果见 E/`delivery-verification-command.json` 和
`delivery-verification.json`；Repository SHA 见 `delivery-identity.json`，不自嵌进被摘要文档。
CMake cache 的嵌入 build ID 仍是历史 `df2144af…+dirty.3f7e17f29bdf`，不冒充新源码身份。

静态核验包括修改范围、3,004 个原证据摘要、原输入/等待/readiness/全文断言函数不变、EXE 标记、
DLL 导出表、git diff --check，以及正式 DLL、测试 DLL、Rime、词表、61 项资源和 cache 不变。
`fix248d1-complete.diff` 是相对本轮入口的增量；交付 tracked diff 仍含继承变更，二者不能混同。
构建工具不在 shell PATH 时使用 cache 中实际存在的绝对工具路径，没有安装工具。

## 4. 未执行范围与下一步

所有测试均 **NOT_RUN**，无新测试退出码。没有全量 CTest、完整 M1、三轮 multilingual、Binding Stress、
安装、注册、commit、push、tag、merge 或 PR。构建通过不代表事件采集已在运行时验证，也不是 Romaji 修复 PASS。

下一步是另一个任务中的单项诊断运行：冻结本轮 Runtime/EXE/DLL/资源身份，使用全新 run-root，
仅运行 profile 4 Japanese Romaji；发生失败时保留超时前完整有界 trace 和后续独立标注的 EndCase 清理。
只有取得真实失败轨迹后才能决定修复位置；源事件真实发生顺序、BeginCase 内事件、Decoder/Fusion 内部
专用归因和真实 popup 可见性仍不在本轮证据中。继续保留 **ROOT_CAUSE_NOT_PROVEN**。

本轮到此停止，状态 **TRACE_BUILD_PASS**。
