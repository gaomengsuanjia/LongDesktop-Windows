# ADR-0005：WAL 落盘与启动自愈

- 状态：已验证（Win10 22H2 实机，模拟崩溃）
- 日期：2026-12-28
- 环境：Win10 Pro 22H2 build 19045.6466，x64
- 对应 spike：`spikes/spike5_wal_recovery.cpp`（复用 `ld::core::MakeMergePlan` / `PlanRecovery`）

## 背景

「安全性大于业务设计」的核心承诺：崩溃、强杀、卸载中断后成员 `.lnk` 完整存在，且还原是一次幂等操作。需验证写前日志真的落盘、启动自愈能在任意一步中断后补完，且不产生半状态或重复文件。

## 实验

每个崩溃点使用独立 case 目录（`build/spike-sandbox/wal/caseN`），内含模拟 `desktop` 与 `desktop\.longdesktop\f_dev`；写两个内容不同的成员文件。用 `ld::core::MakeMergePlan` 生成 4 条 INTENT，写成 journal 文本并用 `CreateFileA` + `WriteFile` + **`FlushFileBuffers`** 真正落盘。分别在「应用 0 / 1 / 2 次移动后」停止（不运行任何退出清理回调），模拟进程死亡；重启后读回 journal、用 `GetFileAttributesA` 扫描每条 src/dst 的存在性，交给 `ld::core::PlanRecovery` 决策，再执行它给出的动作；最后校验两个成员都在隐藏目录、原位置已无、内容指纹一致。另测「src 与 dst 同时存在」的不一致状态。不触碰真实桌面、不删除文件。

spike 用 FNV-1a 作内容指纹（仅验证完整性语义），生产实现按设计用 SHA256。

## 结果

```
case0 (crash before any move): actions=4 moves=2 created=2 -> PASS
case1 (crash after 1 move):   actions=4 moves=1 created=2 -> PASS
case2 (crash after 2 moves):  actions=4 moves=0 created=2 -> PASS
inconsistent-state: safeMode=1 actions=0 (read-only safe mode)
RESULT: PASS - journal flushed, self-healing complete, no file loss
```

三个崩溃点的成员内容指纹全部一致，没有丢失也没有重复。

## 结论与决策

WAL + 启动自愈的机制成立，且 `core` 纯逻辑层足以表达恢复决策，磁盘 I/O 只留在适配层/spike —— 这让崩溃安全可以被单测覆盖。

**本 spike 促成了一处设计修正**：最初 `PlanRecovery` 把「创建夹子 `.lnk`」「改 iconLocation」这类自有产物条目也当作 move 处理，dst 尚不存在时会被判为不一致而进入安全模式，导致正常启动时无法继续。已改为：这两类 op 是**幂等创建**（dst 存在 → MarkApplied；不存在 → ApplyCreation），只有成员移动才按 src/dst 存在性判定。修正已回写进 `core/src/wal.cpp` 并新增单测断言。这正是「先 spike 后业务代码」的价值：在写主链路前就把状态机漏洞暴露出来。

不一致状态（src 与 dst 同时存在）→ 清空全部动作、静默降级只读，符合用户拍板的异常策略。

## 退路

**后续补充（ADR 0007，2026-12-28）**：真实 `TerminateProcess` 故障注入已由 `spike8_terminate_recovery.cpp` 覆盖并通过（4 个强杀点、退出码 9、内容指纹零损失），core 故障注入矩阵与启动自愈路径的 `IsSafeRecoveryMove` gate 同期补上。JSON 截断、卸载中途断电、explorer 重启、OneDrive 桌面重定向仍列 P1 故障注入清单。
