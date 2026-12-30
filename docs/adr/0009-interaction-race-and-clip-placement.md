# ADR 0009：合并竞态的面板实时刷新与新建夹子的落位

- 状态：已实现，等用户实机交互复测
- 日期：2026-12-28
- 关联：ADR 0008（夹子独立化）、ARCHITECTURE.md 安全不变量第 5 条
- 对应验证：`spikes/spike21_clip_placement.cpp`、`--trace`

## 背景（用户实测的两个交互 bug）

1. 把一个应用拖到已存在的夹子里，夹子**马上弹出悬浮面板**，但面板里没有刚拖进来的应用；点其他地方关闭、再点开才有。
2. 把 A 拖到 B 上，期望夹子出现在 **B 原来的位置**，但有概率出现在 explorer 自动排版的位置。

## Bug 1：伪 ACTIVATE 与延迟合并的竞态

`OnMerge` 是事后变换：按钮抬起判 `MERGE` 后先 ARM，等 150ms 让 Windows 自己的 OLE 拖放结束再执行 WAL 事务。OLE drop 结束时 explorer 会伴随一次点击，`DragDetector` 把它判成 `ACTIVATE` → `OpenClipById` 在合并提交**之前**打开面板，`Open()` 拷贝那一刻的 `items` 快照。150ms 后 `kMergeTimer` 正常提交合并，但面板持有旧快照，直到关闭重开（`OpenClipById` 每次 rebuild 真相源）才更新。这正是"马上弹出、内容旧、重开才有"的完整因果。

### 修复：原地刷新，不改交互习惯

用户抱怨的是"弹出的面板内容旧"，不是"不该弹出"，因此**不抑制**这次伴随点击，改为让面板内容活起来：

- `Panel::RefreshItems(items, title)`：更新 `items_` / `title_`、重置 hover/press/滚动、`PrepareIcons` 重建图标缓存后 `Redraw()`；`DrawPanel` 的 `EnsureBitmaps` 在同一 D2D device 上重建位图。编辑标题或正在拖出成员时跳过，避免打断用户。
- `Panel::ItemPathAt(index)`：让 `onLaunch` 回调不再捕获打开时的 `snapshot` 副本，而总是从当前 `items_` 取路径 —— 否则新成员的点击会落在旧快照的越界索引上。
- `Application::openClipId_` + `RefreshOpenClip()`：合并提交、拖出还原、自动解散后，若面板仍开着就 rebuild 真相源并原地刷新；夹子已解散则强制关闭面板。
- `PanelItemsFor(clip)` 抽出公共构造逻辑。

注意：面板打开时 `ProcessRawSample` 直接 return，所以合并只可能来自**已 ARM 的定时器**，不会出现"边拖边合并"打断手势的情况。

## Bug 2：独立夹子是新建项，explorer 不知道它该在 B 的位置

ADR 0008 把夹子改成独立 `.lnk` 后，A、B 一起进隐藏目录，桌面多出一个**全新**文件系统项。explorer 异步把它插入桌面 ListView 时放到第一个空闲网格位，与 B 原来的格子无关；时序不同就会出现"有时对、有时不对"。这不是随机 bug，是独立化的结构性副作用。

### spike21 实证（只读诊断 + 一次可恢复的自有项挪动）

```
style=0x56003a40  LVS_AUTOARRANGE=0      (自动排列是关的)
listview screen rect=(0,0)-(1536,864)    (逻辑像素，125% DPI)
items=67
LVM_GETITEMPOSITION -> 每一项都是 (0,0)  (owner-data 视图读不到位置)
MSAA accLocation   -> (760,374)-(854,461) 物理屏幕像素，可靠
```

`accLocation` 返回的物理坐标与低级钩子 / `accHitTest` 同坐标系；桌面图标网格是 95×123 物理像素。对**自有夹子项**发一条 `LVM_SETITEMPOSITION` 的结果：

| 传入 (x,y) | 立即 accLocation | 700ms 后 |
|---|---|---|
| (304,102) | (285,128)-(379,215) | 不变 |
| (608,299) | (570,251)-(664,338) | 不变 |
| (760,374) | (760,374)-(854,461) | 不变 |

即 explorer 把传入坐标按同一物理坐标系吸附到最近网格，**直接把目标格子的 acc 左上角传进去即可精确落位**，无需 DPI 换算。验证结束后已把 `应用夹 (2)` 挪回 (760,374) 原位。

### 修复：只对自有夹子发一条消息，三阶段有界重试

- `DesktopProbe::ItemRect(index)`（MSAA `accLocation`）、`DesktopProbe::SetItemPosition(index, POINT)`（`LVM_SETITEMPOSITION`，带 120ms 超时，坐标做 16 位范围检查）。
- `OnMerge` 在按钮抬起时快照 `pendingDstRect_ = probe_.ItemRect(dstItem)` —— B 被移进隐藏目录后这个位置就没了。
- `MergeResult::createdNewClip`：只有「新建夹子」才需要摆位；把第三个应用拖进已有夹子不动任何图标位置。
- `kPlaceTimer` 三阶段（200/450/800ms）`PlaceNewClip()`：`probe_.Reopen()` 让异步插入的新项可见 → 按名字找 index → **`IsClipLink` 确认是我们自己的夹子** 才发消息 → 用 `ItemRect` 回读校验（容差 8px）→ 未落位才进入下一阶段，最多 3 次，之后静默放弃。任何一步失败都只影响图标位置，不影响已提交的事务。
- `--trace` 会打 `clip-place stage=… target=(x,y) after=(x,y) onTarget=1`。

## 安全边界的**一处明确放宽**

此前 `DesktopProbe` 的契约是「对 explorer 只读」（ARCHITECTURE 安全不变量第 5 条、SECURITY.md）。本修复把它改成「**读为主 + 唯一一条写视图状态的消息**」：

- 只对 `IsClipLink` 证明是我们自己创建的夹子项发 `LVM_SETITEMPOSITION`；
- 不注入 DLL、不子类化、不改注册表、不改其他任何项的选中/位置/状态、不吞鼠标消息；
- 最坏结果是「夹子图标位置不对」，**没有任何数据风险**（成员 `.lnk`、WAL、索引、还原路径完全不变）；
- 与"不注入 explorer"的承诺不冲突：这是发给窗口的文档化 ListView 消息，不是代码注入。

这条放宽是用户明确要求「夹子应出现在 B 的位置」的唯一可行路径（不注册 COM、不改全局设置时，桌面图标项只能是文件系统项）。若不接受，只需移除 `PlaceNewClip` 的定时器注册即可完整回退，且无需改动数据层。

## 实测轨迹补充：公共桌面项的边界（不是竞态 bug）

新常驻的第一批 `--trace` 记录里，4 次 `verdict MERGE` 后紧跟 `onmerge ABORT: empty path snapshot`，且都涉及显示名「公共应用 A」。根因不是索引竞态：`ItemPath()` 按设计只在 `ctx_.desktopDir`（当前用户桌面）里用 `ResolveLeafSpelling` 解析 MSAA 显示名，而 explorer 的同一个桌面 ListView 同时呈现 `FOLDERID_Desktop` 与 `FOLDERID_PublicDesktop` 的项；`公共应用 A.lnk` 实际位于 `%PUBLIC%\Desktop\`，因此在用户桌面解析不到，快照为空，合并被 fail-closed 拒绝。同批记录里拖 `个人应用.lnk`（用户桌面项）的 `merge-result OK: joined … with 1 new member(s)` 证明主链路正常。

**首轮决策**是保持 fail-closed，只加只读 `PublicDesktopDir()` 诊断。但实测发现多个公共桌面应用均无法拖入，因此**改为只读复制、不放宽写作用域**：

- 共享原件**只读**：`MaterializePublicItem()` 用 `PublicDesktopDir()` + `ResolveLeafSpelling` 找到它，`CopyFileW(..., TRUE)` 复制一份到用户桌面，`UniqueClipPath` 保证绝不覆盖；不移动、不删除、不改属性、不写 `%PUBLIC%\Desktop`。
- 副本是**自有产物**，位于 `ctx_.desktopDir` 内，因此完整复用现有 WAL / guard / 隐藏目录 / `--restore` 链路，数据模型不变。
- `pendingPublicCopies_` 记录本轮创建的副本；ABORT、重试耗尽、`MergeStatus != Ok` 时用 `DeleteOwnProduct` 清理（只删自己刚建的副本），成功则副本已成为成员，路径不再存在。
- `pendingDstRect_` 快照移到复制**之前**，因为插入新桌面项会让 explorer 的 ListView index 重排；路径快照本来就与 index 无关。
- 代价：桌面上的共享原件图标保留，夹子里能看到并启动该应用；还原时副本按原名回到用户桌面。`.url` 仍被 core 白名单拒绝（当时测试了 4 个样本，后续版本已支持），属数据模型约束。

### Bug 1 的第二次修复：不再赌时序

第一轮 `RefreshOpenClip()` 只在 `kMergeTimer` 提交那一刻调用一次，且 `RefreshItems` 失败无任何兜底。实测日志显示 `merge-result OK` 后仍无 `panel-refresh` —— 面板可能在提交前由伴随点击打开、也可能在提交后才打开，一次性刷新本质上仍是竞态。改为**有界内容同步窗口**：

- `kSyncTimer` 150ms × 8（1.2 秒），面板打开即启动，关闭即停止；合并提交时再延长一次。
- `ItemsFingerprint(items, title)` 比较内容，未变化则跳过，避免 8 次无谓重绘。
- `RefreshItems` 返回 false（D2D/DComp 重绘失败、正在编辑标题或拖出中）时 **fallback `ForceClose` + `OpenClipById`** 走完整初始化路径，绝不让陈旧面板留在屏幕上。
- `RefreshOpenClip` 的每一步跳过都写明确 trace，下一次实测可直接定位。

## 验收状态

零警告全量编译、ctest 1/1、core 107/0；`--status` 档位正常；`spike21` 三项位置实证通过且桌面已恢复原位；修复后 `--trace` 常驻已启动。**待用户实测**：① 公共桌面项（公共应用 A / 公共应用 C）拖进夹子 → `public-item copied …` + `merge-result OK`；② 面板开着时拖入 → `panel-refresh <id> items=N ok=1`；③ A 拖 B 新建夹子 → `clip-place … onTarget=1`。日志里若出现 `panel-refresh skip: …` 或 `panel-refresh fallback: reopen …` 会直接说明同步窗口的实际走向。
