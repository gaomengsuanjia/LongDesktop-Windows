# ADR 0008：夹子独立化、图标真实性与即时回显

- 状态：已实现并部分实机验证（Win10 22H2 19045.6466 / 125% DPI）
- 日期：2026-12-28
- 关联：ADR 0003（版本化图标缓存）、ADR 0006（P0 主链路）、ARCHITECTURE.md 安全不变量第 1/2/5 条
- 对应验证：`spikes/spike9`–`spike20`、`--trace`、`--rename`、`--refresh-icons`、实机截图

## 背景

第 3 步交互验收后用户集中反馈三类问题：

1. **夹子不是独立对象**：把 A 拖到 B 后，夹子本体就是 B（名字也叫 B），命名权不在用户手里。
2. **图标不清晰 / 不对**：糊、歪、部分应用（如 `Muse.lnk`）显示白纸图标；自绘的快捷方式角标与系统风格不一致。
3. **交互回显与手感**：拖进/拖出后桌面夹子图标不即时更新；拖出无移动动画；只剩 1 个成员时夹子还在；开合动画不丝滑、透明度低不像玻璃。

本 ADR 记录根因实验、决策与安全边界。所有结论都来自可复现的 spike 或 `--trace` 日志，不靠猜测。

## 决策一：夹子 = 独立桌面对象，命名权交给用户

### 物理约束

不注入 `explorer.exe`、不改全局注册表的前提下，桌面上可交互的图标项只能是 explorer 认识的文件系统项。自定义扩展名只能有固定图标，CLSID 文件夹需要注册 COM 组件，都违背安全 / 极轻优先级。因此夹子的载体仍是 `.lnk`，但**不再是 B 的就地改造**：

- A 拖到 B：A、B **一起**作为成员移入 `Desktop\.longdesktop\<folder-id>\`；
- 另建 `<默认名>.lnk`（默认 `应用夹`，重名自动 ` (2)`，绝不覆盖）；
- `folderId` 由**新夹子路径**派生，而不是由 B 派生；
- 索引按 `.lnk` **内容**（`target` = 自身 exe 且 `args` = `--clip <id>`）识别夹子，按**文件名**取 name，所以资源管理器 F2 改名天然跟随。

### 实现与安全边界

- `desktop_fs`：`UniqueClipPath`（复用 `UniqueRestorePath` 的 ` (2)` 逻辑）、`IsValidClipName`（≤60、无 `\ / : * ? " < > |`、无首尾点/空格、无控制字符）。
- `merge_flow` 的 else 分支：新增 fail-closed（目标必须存在、必须是桌面根直接子项、必须是 `.lnk`）；WAL 结构不变，`CreateClip` 本就是 ownProduct 步骤，只换 clipPath。
- `RenameClip(id, name)`：校验 → `IsClipLink` 确认自有 → **`MoveFileW` 改名而非删除重建** → `SHCNE_RENAMEITEM` + 图标通知 → rebuild / cache / probe；`--rename <id> <名字>` 用 `CommandLineToArgvW(GetCommandLineW())` 取中文宽参数；`RebuildOwnProducts` 第一遍会为缺链接的 clip 重建独立夹子链接。
- 面板内联标题编辑：DComp / layered 上子 Edit 控件不可合成，因此不用子窗口，改为自绘编辑态（`WM_CHAR` 含 IME 结果、退格、回车提交、Esc 取消、首次输入替换、编辑态忽略 KILLFOCUS）；`onRename` 返回 bool 供失败回滚。
- `spike20`：`应用夹` 已占用 → `应用夹 (2).lnk` 且不存在覆盖；`../escape`、`a/b`、`C:bad`、尾空格全部拒绝。

### 诚实边界

explorer 对**任何** `.lnk` 都强制绘制快捷方式箭头；唯一关闭手段是改 `HKCR\lnkfile\IsShortcut` 或 `Shell Icons\29`，都是全局注册表改动，不可接受。结论：去掉所有自绘角标，夹子 ico 左下角留干净玻璃给系统角标，成员图标不带角标。

## 决策二：图标必须用应用本来的图标

### 根因（`spike12`–`spike19` 逐个实证）

- **糊**：`spike12` 证明原始 120px 桌面图标本身清晰，糊来自合成/缩放链路；`kCell` 用 60px 但真实 ico 帧是 64px，二次插值；`PrepareIcons` 按逻辑尺寸请求后又在 D2D 里拉伸。
- **歪**：旧 `kGridLeft = 256-(3*60+12)-8 = 56`、`kGridTop = 16`，为避开 explorer 箭头把 3×3 网格推到右上。
- **白纸图标**：`Muse.lnk` 是 UWP 快捷方式，无 `target` / `iconLocation`；且进程设为 `PER_MONITOR_AWARE_V2` 后 `IShellItemImageFactory` / `SHGFI_ICON` / `IExtractIcon` **都返回白纸通用图标**（DPI-unaware 进程才拿到真实图标）。`PrepareIcons` 又把 `orphan=true` 当作「不取图标」→ 灰方块。
- **面板全透明**：`D2D1_LAYER_PARAMETERS1` 的 geometry 必须来自 **dc 自己的 factory**（`dc->GetFactory`）；`Renderer` 独立 `D2D1CreateFactory` 建的 geometry 传给 DComp device context 会 `D2DERR_WRONG_FACTORY (0x88990012)`，`EndDraw` 丢弃整批。由 `spike13` 离屏快照抓到。

### 修复

- `icon_writer`：256px ico，`kCell 60→64`、网格四边等距 26px 居中、`kBadgeSlot=6` 留空并顺延成员；玻璃板加对角柔光 / 内阴影；重建 alpha 通道、钳制 stray straight-alpha 像素；`ExtractFactoryIcon` 兜底；`BlendCell` 走 1:1 直拷分支。
- `ExtractUwpIcon`：**只读扫描自有 `.lnk` 的 UTF-16 字符串**，仅接受 `<盘符>:\Program Files\WindowsApps\<包>`，取 `Assets\*.ico` 再 `SHDefExtractIconW`；任何异常 fail-closed 回退浅玻璃片 + 首字母。不写、不执行、不访问包内其他内容。
- `renderer`：缓存 `ID2D1Bitmap1`（`EnsureBitmaps`）、`PanelIconSize` 吸附到标准帧（64/96…，容差 8%）、删 `DrawLinkBadge`、失败回退首字母玻璃片；`DrawPanel` 加 `titleEditing`。
- `panel`：`Redraw()` 固定 `dc->SetDpi(96,96)`；拖动时禁止整面 Redraw；ghost 与缓存图标 1:1。

## 决策三：即时回显靠精确通知，不靠全局广播

`spike15` 用 `PrintWindow(desktopListView, PW_RENDERFULLCONTENT)` 离屏截图，把自有夹子 `.lnk` 的 `iconLocation` 临时换成洋红标记 ico 再还原，做 A/B：

| 策略 | 洋红像素（换前 → 换后） |
|---|---|
| 旧：无 `SHCNF_FLUSH` 的 `UPDATEITEM` + 过早 `ASSOCCHANGED` | 139 → 139（不刷新） |
| 新：三阶段精确通知 | 139 → 3342（刷新） |

原因是 explorer 把我们的通知与 `IPersistFile::Save` 自己的通知合并后读到了**旧** `iconLocation`。修复：

- `shell_link`：所有通知加 `SHCNF_FLUSH`；`NotifyIconUpdate(clip, icon, flushImageList)` **同时通知 `.lnk` 和新版 `.ico` 路径**，可选刷系统图像列表；`NotifyClipRename` 发 `SHCNE_RENAMEITEM`。
- `app`：三阶段 180 / 420 / 700ms（后两阶段刷图像列表），`--refresh-icons` 只重建自有产物；`kMergeDelayMs 220→150` + 有限 2 次 110ms 重试（文件未落地时仍 fail-closed）、幂等窗口 600→450ms、`kRefreshDelayMs 600→200`。
- 拖出还原走 WAL 反向 guard；剩 1 个成员自动解散（`DisbandClip`）；`OpenClipById` rebuild 后避免悬空指针；`ItemPath` 按真实目录项解析大小写（修 `lolPing.lnk` 丢失大小写）；`kRefreshTimer` 二次刷新。

## 视觉与交互打磨

面板背景一次性抓屏 → 1/4 降采样 → 2 遍可分离盒式模糊 → **强去饱和**（Acrylic 不是模糊照片），圆角 geometry 裁剪 + 双层描边 + 顶部高光 + 标题栏分隔线/计数 + 完整 5×4 卡片网格（含空槽）+ hover 描边 + footer 底条；开合动画与拖出 ghost 重做，拖出确认改 `ForceClose()`。

## 交互命中探测（`spike9`–`spike11`）

125% DPI 下 `LVM_HITTEST` 全返回 -1、owner-data 的 `LVM_GETITEMTEXTW` 取不到文本，改用 MSAA `IAccessible::accHitTest` / `get_accName`；公共桌面项（不在用户桌面目录）按 fail-closed 边界拒绝，避免越出影响域。

## 安全性复核

以上所有改动**没有放宽任何核心不变量**：成员 `.lnk` 仍只移动不删除不改写内容；UWP 图标提取是只读字符串扫描 + 白名单路径；改名只 `MoveFileW` 自有 `.lnk`；图标通知只发 `SHChangeNotify`；所有恢复动作继续过 `IsSafeRecoveryMove` + `MoveInsideDesktop` 纵深校验。验收时隐藏目录内 5 个成员 SHA256 与 `polish-before.txt` 基线逐项一致。

## 验收状态

零警告全量编译、ctest 1/1、core **107/0**；`--status` / `--panel-preview` / `--rename` 幂等通过；`spike20` 拒绝非法名。

以下为真实拖放的 `--trace` 记录，路径、应用名和夹子编号已替换。

```
rename OK: %USERPROFILE%\Desktop\应用夹.lnk -> ...\111.lnk
extract OK: Example.lnk -> Desktop; icon v11
verdict MERGE src=1 dst=65     (dst 是 应用夹.lnk，不再是某个成员 B)
onmerge ARM src=...\Example.lnk dst=...\应用夹.lnk
merge-result OK: joined f_example_b name=应用夹 with 1 new member(s)
icon-refresh ...\应用夹.lnk icon=...\f_example_b_v3.ico stage=0/1/2 flush=0/1/1
```

最终桌面并存两个独立夹子：`常用`（旧 `f_example_a`，改名而来，4 个成员）与 `应用夹`（新 `f_example_b`，4 个成员），`folders.json` 与隐藏目录结构一致；`应用夹` 默认名被释放后可再次使用，` (2)` 只在重名时出现。

**尚未实机验证**：Win11 Acrylic 完整档、动画主观平滑度（用户主观评价）、性能优化（面板峰值 102.3 MB 仍列 P1）。
