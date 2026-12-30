# 版本验证记录

各节记录相应版本的测试条件和结果，历史记录中的行为可能已在后续版本改变。示例中的个人路径和夹子编号已替换。测试截图及日志仅在本地保存。当前操作方法见 [README](../README.md)，诊断工具参数见 [spikes](../spikes/README.md)。

## 0.1.12 验证范围

`spike29_merge_overlay` 在独立测试窗口调用 Windows `DoDragDrop`，检查单文件、取消、多选、只允许移动、来源不匹配和复制模式。加 `--check-desktop` 可短暂显示透明命中层，核对真实桌面可见与被遮挡图标的命中情况，不拖动、启动或改写桌面快捷方式。

## 0.1.11 验证范围

`spike28_panel_zoom <成员目录> --warm` 在独立测试窗口验证预热、首次与连续打开、模拟释放空闲图形资源后再次打开、动画中取消、标题编辑及透明边角。测试分别记录按下准备与松开后提交动画的耗时，未包含资源管理器的点击命中检测。

## 0.1.10 验证范围

`ld_shortcut_tests` 检查四边覆盖、圆角透明、系统箭头留白、1 至 4 个成员布局、超过 4 个成员时预览保持稳定，以及 48、60、96、256 像素下的 ICO 加载。

## 0.1.9 验证范围

`ld_shortcut_tests --observe-shell` 模拟同名公共残影和个人图标同时显示、个人图标未显示、同名文件内容不同、用户取消隐藏和清单外文件等情况。检查单项通知、文件内容、属性和清单。`spike21_clip_placement --shared-view` 只读列出清单中各名称对应的实际桌面图标及其来源。

## 0.1.8 验证范围

`ld_shortcut_tests --observe-shell` 在临时目录模拟将 ToDesk 放到公共桌面的向日葵上，检查两个成员、公共原件、隐藏属性和还原结果，同时监听 Windows 对指定路径的通知。

## 0.1.7 验证范围

`ld_shortcut_tests` 检查 0 至 9 个成员的图标生成、页签颜色稳定性、透明边角、系统箭头留白和 48、60、96、256 像素的加载结果。`spike16_hidden_preview <成员目录> [预览数量]` 可在当前工作目录生成 `spike16_hidden.ico`，不修改原快捷方式。

## 0.1.6 验证范围

`spike28_panel_zoom` 在白底窗口上检查面板打开、改名、取消、保存及关闭时四角的像素，同时检查原生输入框是否可点击、可选字。关闭测试覆盖取消编辑后点击应用，以及正在编辑时点击面板外。

## 0.1.5 验证范围

`spike28_panel_zoom` 可传入含快捷方式的目录，以独立窗口测量按下时的设备准备、松开后的面板初始化和可交互时间。它还检查改名输入框的焦点、选区像素、局部插字、模拟输入法组字、非法名称、重名、保存与取消。测试使用模拟保存回调，不改动桌面夹子。快捷方式集成测试覆盖成员变动及外部改名后打开夹子的情况。

## 0.1.4 验证范围

`ld_shortcut_tests` 覆盖普通和 Steam 快捷方式移出、文件占用时恢复属性、同名文件保护及内容校验。在 Windows 桌面会话中追加 `--observe-shell` 可检查测试目录中两种快捷方式的 `SHCNE_CREATE` 通知，并确认收到通知时目标文件已可见。

## 0.1.3 验证范围

布局测试覆盖 0 到 25 个成员、100% 到 200% 的四档显示缩放、卡片间隙与负坐标副屏。离屏快照用 `spike13_panel_snapshot` 生成。独立窗口诊断 `spike28_panel_zoom` 测量展开时的可见边界，并检查卡片点击、关闭及禁用动画时的行为。

## 0.1.2 验证范围

新增 `Counter-Strike 2.url` 加入已有夹子的回归测试，检查移出通知数量、原路径消失、夹内文件保留、还原内容一致。实机上已验证单项通知可以清除旧图标，未重新拖动用户的快捷方式。

Release 构建通过。核心测试共 114 项断言，另有独立目录中的快捷方式集成测试，覆盖遮挡判断、模拟 Steam 快捷方式、混合合并、图标提取、加入已有夹子、移出及冲突还原。尚未实测真实窗口遮挡、Steam 游戏启动及桌面刷新观感。

## 0.1.0 历史验证记录（2026-12-28，Win10 22H2 build 19045 实机）

`core` 单测 **107 项断言全通过**（`ctest`，含故障注入矩阵与独立夹子路径断言）；spike 1–20 全部编译并运行，前 8 个的结论见 [docs/adr/](adr/)，9–20 为交互/图标/视觉诊断：

| spike | 结论 |
|---|---|
| 1 ListView 跨进程只读 | PASS：发现 `SysListView32`、71 个图标、`LVM_GETITEMPOSITION`/`LVM_HITTEST` 跨进程读回正常，架构一致 |
| 2 低级鼠标钩子 | PASS（机制）：安装/卸载干净、收到真实输入、不吞消息；**「拖 A 落 B」判定仍待实机交互验证** |
| 3 版本号图标绕缓存 | PASS：v1 红 → v7 蓝即时生效，无需删缓存或重启 explorer |
| 4 材质 / 圆角 / DComp | PASS：Win10 上文档化 backdrop 与圆角属性按预期失败（`E_INVALIDARG`），分层窗口 alpha 与 DirectComposition 可用；**Win11 Acrylic 完整档未验证** |
| 5 WAL 崩溃自愈 | PASS：3 个崩溃点均从 `FlushFileBuffers` 落盘的 journal 完整恢复，无丢失；并促成 core 状态机一处修正 |
| 6 DComp surface 参数 | FAIL（预期内）：`DCompositionCreateDevice(nullptr)` 的设备上 `CreateSurface` 返回 `0x8000000E`，四种 alpha 组合全不可用 |
| 7 DComp 设备链 | PASS：`D3D11 → IDXGIDevice → ID2D1Device → DCompositionCreateDevice2 → CreateSurface → BeginDraw(ID2D1DeviceContext)` 全线可用 |
| 8 真实强杀故障注入 | PASS：4 个 `TerminateProcess` 强杀点（退出码 9）均从落盘 journal 完整恢复，内容指纹零损失、恢复动作全过 guard |
| 9–11 桌面命中探测 | `LVM_HITTEST` 在 125% DPI 下全返回 -1、owner-data 的 `LVM_GETITEMTEXTW` 取不到文本；改用 MSAA `IAccessible::accHitTest` / `get_accName`；公共桌面项按 fail-closed 边界拒绝 |
| 12 图标诊断 | 原始 120px 桌面图标清晰，模糊来自夹子合成/缩放链路，而非系统图标本身 |
| 13 离屏面板快照 | D2D 离屏 target + `TARGET\|CPU_READ` 之外的 readback 才能抓到面板像素；由此定位 `D2DERR_WRONG_FACTORY` 整批绘制丢弃。现支持 `dark` 参数离屏验证深色主题，并用于面板玻璃材质的改前/改后像素对比 |
| 14–19 成员图标 | UWP 快捷方式（如 `StoreApp.lnk`）无 `target`/`iconLocation`；PMv2 下 `IShellItemImageFactory`/`SHGFI_ICON`/`IExtractIcon` 全返回白纸通用图标，改为只读扫描 `.lnk` 内 `<盘符>:\Program Files\WindowsApps\<包>` 并取 `Assets\*.ico`，fail-closed |
| 15 图标回显 | 用 `PrintWindow(desktopListView, PW_RENDERFULLCONTENT)` + 洋红标记 ico 做 A/B：旧通知策略洋红像素 139→139（不刷新），三阶段 `SHCNF_FLUSH` 策略 139→3342（刷新） |
| 20 夹子独立化 | `应用夹` 已占用 → `应用夹 (2).lnk` 且不覆盖；`../escape`、`a/b`、`C:bad`、尾空格全部拒绝；WAL `CreateClip` 指向独立路径 |
| 21 新夹子落位 | `LVS_AUTOARRANGE=0`、`LVM_GETITEMPOSITION` 全返回 (0,0)、MSAA `accLocation` 可靠；对自有夹子发 `LVM_SETITEMPOSITION` 传目标格 acc 左上角即可精确吸附并保持 700ms |
| 25 面板诊断点击 | 向真实 `LongDesktopPanel_v1` 窗口投递 WM_LBUTTONDOWN/UP，验证 `--clip` 后备面板存活且 `onLaunch` 能调用 `ShellExecuteExW` |
| 26 托盘真实输入 | `SetCursorPos` + `mouse_event` 定位托盘图标 / 溢出区并右键，验证图标真实可见 |
| 27 dispatch 信号 | 按 `NOTIFYICON_VERSION_4` 格式投递托盘回调 / `WM_COMMAND`，确定性验证菜单、打开夹子、自启开关与右键退出 |

主链路运行验证：`--dry-run` 常驻私有内存 **3.25 MB**、强杀后桌面 46 → 46 个文件不变；`--panel-preview` 打开居中 3/5 面板、渲染 23 项真实图标、提交 DComp 动画、自动关闭并干净退出；`--restore` 在无夹子时为空操作。

第一版可用性补齐也已实测：exe 带 `0.1.0` 版本资源、`--version` / `--help` 正常；`--install --shortcut-dir <沙箱>` 创建 3 个入口且拒绝覆盖同名外来 `.lnk`；`--uninstall --shortcut-dir <沙箱>` 先执行还原、只删自有 `.lnk`、外来快捷方式与目录均保留；`--status` 诊断文本带版本号。
崩溃安全验收（第 2 步）：core 故障注入矩阵覆盖 5 个崩溃点、篡改 journal、截断与幂等重放；`spike8` 做真实 `TerminateProcess` 强杀；实机 `--dry-run` 常驻被 `taskkill /F` 强杀后，**桌面顶层 35 个文件的名称 + SHA256 前后完全一致**，`--restore` 空操作、`--status` 档位正常、无隐藏目录与 journal 残留。验收还抓到并修掉一个安全缺口：启动自愈原本直接信任 journal 路径，现由 core 纯逻辑 `IsSafeRecoveryMove` + shell 纵深防御把恢复动作限制在「桌面 `.lnk` → `Desktop\.longdesktop\<id>\`」。详见 [ADR 0007](adr/0007-crash-safety-acceptance.md)。

第 3 步交互验收（用户实测，Win10 22H2 / 125% DPI）：拖 A 到 B 合并成功、第三个应用加入成功、从面板拖出还原成功、剩 1 个成员自动解散、面板内点击标题改名成功（`应用夹.lnk → 111.lnk`，`trace.log` 有 `rename OK`）、拖进/拖出后桌面图标即时回显。图标链路同步收口：256px ico 内 3×3 每格 64px 真实帧 1:1 绘制、四边等距 26px 居中、去掉自绘角标、UWP 图标可提取、D2D 位图缓存 + 标准帧尺寸吸附；面板改高透玻璃（强去饱和背景、圆角双层描边、5×4 卡片网格、标题栏与 footer），开合动画与拖影重做。所有改动后隐藏目录内成员 SHA256 与 `polish-before.txt` 基线逐项一致。

新架构实机链路也已跑通（`--trace` 记录）：拖两个 `.lnk` 生成**独立 `应用夹.lnk`**、继续拖入第 3/4 个 `merge-result OK`、从面板拖出 `extract OK`、旧夹子改名 `应用夹 → 111 → 常用` 后仍可点击展开、三阶段 `icon-refresh stage=0/1/2` 全部发出。桌面同时存在两个互不干扰的夹子（`常用` 与 `应用夹`），`folders.json` 索引与目录结构一致。

交互竞态收口（ADR 0009）：拖进已有夹子时面板原地刷新（不再要关掉重开才看到新成员），新建夹子落位到被拖放的 B 原网格位；`trace.log` 的 `panel-refresh` / `clip-place` 为判定依据。

共享桌面完整收纳与半透明幽灵修复（ADR 0010 / 0011）：公共桌面项只读复制后走标准链路，合并提交后才给原件加 `HIDDEN|SYSTEM`，清单按「我们加的位掩码」精确撤销。`--sync-shared` 首跑 `hidden 0, upgraded 3`，`spike21` 桌面项列表实证 测试快捷方式 由 2 项降到 1 项、幽灵图标全部消失，连跑两次幂等。

托盘与启动入口（[ADR 0013](adr/0013-tray-and-startup-entry.md)，用户开机后反馈「单击点不开 / 双击展开但点应用不启动」）：根因是**开机后根本没有常驻进程**（既没自启、也没运行过 `install.cmd`），以及 `--clip` 兜底进程被 1500ms `kProbeOnlyTimer` 提前退出。修复后 `tray add=1 autostart=1`、`clip command ... open=1` 存活 > 4s、`panel launch index=0 ok=1`；`tray context menu clips=2`、`tray menu cmd=1002` → `tray exit requested` → `message-loop exit`；有常驻实例时双击走 `clip command skipped: resident listener running`，不再开第二份面板。`--install created=3`，`--enable-autostart` / `--disable-autostart` 双向核对 HKCU Run 值。

**仍未验证**：Win11 系统 Acrylic、动画主观平滑度、性能优化（面板峰值 102.3 MB，列 P1），以及真实桌面上的合并中途强杀 / JSON 截断 / 卸载中断注入（沙箱已覆盖，实机注入按风险取舍不做，见 ADR 0007）。详见 [ADR 0006](adr/0006-p0-main-chain-verification.md) 与 [ADR 0008](adr/0008-clip-identity-and-live-feedback.md)。

面板玻璃材质重做（[ADR 0012](adr/0012-panel-glass-material.md)）：撤销可缩放尺寸方案后，全部精力收回到 1×1 与展开面板的观感。三轮离屏对比 `spikes/panel_before.bmp` → `panel_v2.bmp` → `panel_v3.bmp`，真机 `--clip` 截图 `spikes/panel_live_v3.bmp` 显示 7 个真实彩色图标清晰、玻璃透出壁纸、卡片与空槽层次分明；`panel_edit_v3.bmp` 验证改名态、`panel_dark_v3.bmp` 验证深色分支；`--refresh-icons` 后 `spikes/clip_icon_v2_zoom.png` 实拍桌面夹子 ico 与新面板同色温。零警告全量编译、ctest 1/1、core 107/0、`--status` 正常、`--sync-shared` 两次 `0/0` 幂等，共享清单 8 行 `|6` 完好、无幽灵图标，`tiles.json` 不存在（纯 1×1）。
