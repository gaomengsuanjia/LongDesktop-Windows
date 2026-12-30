# ADR 0007：第一版崩溃安全验收与自愈路径 guard 修复

- 状态：已验证（Win10 22H2 19045.6466 实机）
- 日期：2026-12-28
- 关联：ADR 0005（WAL 崩溃安全）、ADR 0006（P0 主链路）、ARCHITECTURE.md 安全不变量第 4/6 条
- 对应验证：`core/tests/test_main.cpp`、`spikes/spike8_terminate_recovery.cpp`、`build/verify/`

## 背景

ADR 0005 的 spike5 只做「进程不清理就返回」的确定性模拟崩溃，并明确把**真实 `TerminateProcess` 强杀**、JSON 截断、卸载中途断电列为待补的故障注入清单。第一版成品定版前需要把这一层补上，同时复核「core 硬 guard 是任何写操作唯一入口」这条安全不变量在**启动自愈**路径上是否真的成立。

## 实验

### 1. core 层故障注入矩阵（自动化，无文件系统依赖）

`PlanRecovery` 的 4 步事务上模拟「journal 已 `FlushFileBuffers` 落盘 → 执行 k 步 → 进程死亡」，k 从 0 到 4 全覆盖；每个崩溃点断言：不进 safe mode、动作数与 journal 数相等、无 `EnterSafeMode`、每个 `ApplyPendingMove` 通过 `IsSafeRecoveryMove`、重复调用决策一致。另加篡改 journal 目标指向 `c:/windows/system32/evil.lnk`、截断 journal、幂等重放只产生 `MarkCommit`、恢复动作合法性 9 个边界用例。单测从 67 项断言增至 **90 项**。

### 2. 真实 `TerminateProcess` 强杀（spike8，沙箱）

父进程在 `build/spikes/Release/spike-sandbox/kill/run<pid>/case<k>/` 写 2 个假 `.lnk` 与一份 flush 过的 journal，启动**自身**的子进程读 journal 执行 k 步、写 flushed `ready` 标记后 `Sleep` 挂起；父进程等到标记后 `TerminateProcess(child, 9)`，验证退出码为 9（证明是硬杀而非自然退出），再做启动自愈并校验内容指纹与自有产物。只用 FNV-1a 作内容指纹（生产用 SHA256），**不触碰真实桌面，不删任何文件**。

### 3. 实机强杀 / 还原回归（真实桌面，只读核对）

1. 记录 `%USERPROFILE%\Desktop` **顶层 35 个文件**的名称 + SHA256 清单。
2. 启动 `LongDesktop.exe --dry-run` 常驻（实测私有 3.46 MB），用 `taskkill /F /PID` 强杀。
3. 再取清单 `diff`，随后跑 `--restore`、`--status`，第三次取清单 `diff`，并检查 `.longdesktop` 与 `%APPDATA%\LongDesktop\` 残留。

写入范围仅 `%APPDATA%\LongDesktop\` 下程序自有数据；**不创建夹子、不隐藏或移动任何桌面 `.lnk`**。

### 4. 明确不做的一项

没有在真实桌面上构造「篡改 journal + 存在的真实成员 .lnk」来实证 guard：若修复无效，代价是把用户桌面上一个真实快捷方式移出桌面。该场景改由 core 纯逻辑断言 + spike8 沙箱覆盖，属于有意的风险取舍。

## 结果

| 项目 | 实测 |
|---|---|
| `ctest` | 通过，`checks=90 failures=0`，编译零警告 |
| 崩溃点矩阵 | 5 个崩溃点全部「完整决策 + 动作全过 guard + 决策确定性」 |
| 篡改 journal | `PlanRecovery` 会给出 `ApplyPendingMove`，但 `IsSafeRecoveryMove` 拒绝并给出原因 |
| 截断 journal | safe mode、0 动作（无部分写入） |
| spike8 | 4 个强杀点（0/1/2/3 步）全部 PASS，`hardKillExit=9`、`journal=4 actions=4`、内容指纹全一致、自有产物齐全；`RESULT: PASS - real process death, durable journal, zero file loss` |
| 实机强杀 | PID 7608 被 `taskkill /F` 终止；前后 35 个顶层文件名称 + SHA256 `DESKTOP IDENTICAL` |
| `--restore` | `members=0 clips=0 icons=0`（空操作），退出码 0 |
| `--status` | `version: 0.1.0`、`safe mode: off`、档位与 ADR 0006 一致 |
| 残留 | 桌面无 `.longdesktop`；`%APPDATA%\LongDesktop\` 只剩 `icons\`（空）、`last-output.txt` 与 `.bak`，无 journal / `folders.json` 残留 |

### 抓到并修掉的安全缺口（本 ADR 的主要产出）

`Application::StartupRecovery` 原先把 journal 里的 `src`/`dst` 直接交给 `MoveInsideDesktop`，**没有经过 `CheckCandidate` / `IsUnderRoot`**；而 `MoveInsideDesktop` 本身只检查 `PathExists(dst)` 与 `MoveFileW`，注释却要求调用方已通过 guard。journal 位于 `%APPDATA%`（桌面之外），可能被截断、被其他程序改写或被手工编辑 —— 一旦内容异常，启动自愈理论上可以移动桌面树之外的文件，违背安全不变量第 4/6 条。

修复（三层，均 fail-closed）：

1. `core/wal.h/.cpp` 新增纯逻辑 `IsSafeRecoveryMove(action, desktopRoot, reason)`：只允许「桌面 `.lnk` → `Desktop/.longdesktop/<folder-id>/<leaf>`」，拒绝越出桌面根、非 `.lnk`、目标不在隐藏目录、缺 folder id、源已在隐藏目录、非 move 类动作、空 root。可单测、不依赖 Win32。
2. `app/src/application.cpp` 在 `ApplyPendingMove` 分支调用它；拒绝时置 `safeMode`、记录原因、立即返回，**不执行任何移动**。
3. `shell/src/desktop_fs.cpp` 的 `MoveInsideDesktop` 加纵深防御：两端都必须 `IsUnderRoot` 且为 `.lnk`，即使将来有新调用方忘了 guard 也无法越界。

## 结论与决策

- ADR 0005 遗留的「真实 `TerminateProcess` 故障注入」已补上并 PASS：**真实进程死亡、无回调无 flush，落盘 journal 足以完整自愈，零文件损失**。
- 安全不变量不变，但落地方式从「靠调用方自觉」改为「core 纯逻辑 gate + shell 纵深防御」，journal 正式按**不可信输入**处理。
- 检测异常时仍是静默降级只读（不弹窗），恢复靠启动自愈与还原入口；guard 拒绝导致的合法恢复停滞会表现为 safe mode，用户仍可一键还原。
- 仍未覆盖（P1）：explorer 重启、OneDrive 桌面重定向、卸载中途断电、JSON 截断的实机注入、真实交互拖拽合并、Win11 Acrylic 完整档。静默降级本身按设计无可见输出，未做实机注入验证。

## 退路

若后续实机发现 `IsSafeRecoveryMove` 过严误拒合法恢复（例如未来隐藏目录改名），按既定策略静默降级只读，用户用开始菜单「还原桌面」/ `restore.cmd` 一键还原；不允许为了放行而放宽 guard，只能扩展白名单并补单测。
