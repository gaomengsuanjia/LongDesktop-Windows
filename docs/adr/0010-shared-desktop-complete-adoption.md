# ADR 0010：共享桌面快捷方式的完整收纳（唯一跨账户写）

## 背景

ADR 0009 之后，「很多应用拖不进来」被定位为 `FOLDERID_Desktop` 与 `FOLDERID_PublicDesktop` 合并在同一个 explorer ListView 里，而 `ItemPath()` 只解析用户桌面。首轮修复是**只读复制**：`MaterializePublicItem()` 把共享 `.lnk` 复制一份到用户桌面，副本走标准 WAL/guard/隐藏目录链路。

实测两个公共桌面项都能拖入夹子，但夹子里和桌面上仍同时显示同一个应用。

## 决策

给共享原件加**一个可逆的 `FILE_ATTRIBUTE_HIDDEN` 位**，而不是移动/删除/改写它。这是当前用户作用域之外的唯一写操作，约束全部写死在代码里：

- `shell/src/shared_hidden.cpp`：`IsSharedShortcut()` 用 `core::IsUnderRoot` + 直接子级 + `.lnk` 后缀做纵深防御，只有 `FOLDERID_PublicDesktop` 的直接 `.lnk` 子项能被处理；
- `HideSharedShortcut()`：**清单先落盘（INTENT，原子写）→ 再改属性（APPLY）**；原本已有 HIDDEN 位的项直接返回 `true` 且不登记（尊重用户自己的隐藏设置）；属性失败则回滚清单并返回 false，调用方静默降级为「只复制」，日志 `public-item hide FAILED`；
- 只在 `MergeEngine::Execute` 返回 `Ok` **之后**才隐藏（`pendingPublicSources_`），任何失败/中止都 `CleanupPublicCopies()` 且共享原件完全不动；`--dry-run` 不复制也不隐藏；
- 清单 `Desktop\.longdesktop\shared-hidden.txt` 为 UTF-8 一行一路径，`UnhideAllShared()` 在 `RestoreAll` 删除隐藏目录之前逐项清 HIDDEN 位并删清单自身及 `.tmp`/`.bak`；幂等，用户已手动取消隐藏的项跳过；
- `SyncSharedHidden()`（`--sync-shared`，**显式命令、不在启动自愈里静默运行**）：只对**字节完全一致**（SHA256）的同名副本存在于用户桌面或隐藏目录的共享项补齐隐藏位，用于修复上一版遗留状态；
- `RestoreReport::sharedUnhidden` 让 `--restore` 输出可核对。

## 代价与最坏情况

共享原件对其他账户也变成不可见，直到 `--restore` / 卸载撤销。文件本身完好、内容零改写，最坏只是「图标暂时看不见」，属于既有安全模型已承诺的故障等级。用户此前把「安全性大于业务设计」列为第一优先级，因此这条放宽由用户实测反馈明确触发，而非程序自行决定；SECURITY.md、ARCHITECTURE.md 第 5 条、README 均已同步，且提供显式回退路径。

## 验收

零警告全量编译、ctest 1/1、core 107/0。实机 `--sync-shared` 首跑 `hidden 2`，清单 2 行，`Get-Item -Force` 确认 `公共应用 A.lnk` / `公共应用 B.lnk` 属性为 `Hidden, Archive`；第二次跑 `hidden 0`（幂等）。桌面现在只剩用户桌面各一份副本，共享原件已隐藏。新拖拽链路的 `public-item hidden …` 待用户实测；`--restore` 的撤销路径由清单 + 代码审查覆盖（未实机执行还原，避免解散现有夹子）。
