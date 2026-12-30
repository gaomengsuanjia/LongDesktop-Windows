# 架构与安全不变量

本文描述已定稿的设计与当前落地状态。四个适配层、P0 主链路、交互拖放 / 拖出还原 / 夹内改名 / 图标即时回显均已实现并实机跑通；Win11 完整档未经实机验证。实测结论见 `docs/adr/0006-p0-main-chain-verification.md`、`0007-crash-safety-acceptance.md` 与 `0008-clip-identity-and-live-feedback.md`。

## 1. 安全不变量（地基，先于任何业务代码）

这些约束是硬性的，任何实现都不能绕过：

1. **桌面文件系统是唯一真相源**。`folders.json` 只是可重建的索引缓存；程序、索引、图标缓存全部消失时，扫描目录结构仍能重建全部映射。
2. **成员原始 `.lnk` 和 `.url` 永不删除、永不改写内容**。只做「移动到 `Desktop\.longdesktop\<folder-id>\` 并设 `HIDDEN|SYSTEM`」与「移回原位、去隐藏属性」。还原是零信息损失操作（名称、参数、工作目录、图标位置全部保留）。
3. **写前日志（WAL）**：任何改桌面的动作先落盘 `INTENT`（含原路径、目标路径、SHA256）并 `FlushFileBuffers`，再逐步应用，最后写 `COMMIT`；每步幂等。启动时**在画任何 UI 之前**读 journal 补完或回滚。退出回调只作优化，不作为依赖（强杀没有任何回调）。
4. **core 硬 guard**：候选路径必须是桌面（或我们的隐藏目录）的子路径、扩展名必须是 `.lnk` 或 `.url`、不是符号链接/junction、大小在合理范围；任一不满足即拒绝本次合并、桌面完全不动。**启动自愈同样受 gate**：journal 按不可信输入处理，每条恢复移动先过 `IsSafeRecoveryMove`（只允许同类型快捷方式在两端移动「桌面 ↔ `Desktop\.longdesktop\<id>\<leaf>`」），`MoveInsideDesktop` 再做一次 `IsUnderRoot` 纵深校验；拒绝即静默降级只读。见 ADR 0007。
5. **影响域边界**：只写桌面目录内的 `.lnk`、`.url` 与自有产物；`IShellLink::GetPath` 只读目标字符串，绝不把它当作写操作的目的地；对 explorer **读为主**，唯一例外是对 `IsClipLink` 确认过的自有夹子项发一条 `LVM_SETITEMPOSITION`，把新建夹子钉在被拖放的 B 原来的网格位（ADR 0009，三阶段有界重试、失败静默放弃、最坏只影响图标位置）。用户明确要求的**第二处例外**：共享桌面快捷方式的 `FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM` 两个可逆属性位（清单记录我们实际加的掩码，先写清单再改属性，`--restore` 按掩码逐项撤销，见 SECURITY.md / ADR 0011），用于消除「夹子里外面都有」；不移动、不删除、不改共享项内容。程序会删除的只有自有产物（夹子 `.lnk`、生成的 `.ico`、journal、`folders.json`、自建开始菜单入口）。**默认不做自启项；用户显式开启开机自启时唯一的注册表写是 `HKCU\...\Run\LongDesktop`**（默认关、可撤销、卸载清除，见 ADR 0013），不写 HKLM、不建计划任务/服务。
6. **卸载**：第一步 `RestoreAll`（幂等，冲突时加后缀不覆盖），最后才删自己。开始菜单的独立「还原桌面」入口与主链路同期上线：`shell/shortcuts.cpp` 在当前用户 `FOLDERID_Programs\LongDesktop` 下创建「启动 / 还原桌面 / 卸载」三个 `.lnk`，白名单是 `target == 自身 exe && args ∈ {空, --restore, --uninstall}`，因此绝不覆盖或误删外来快捷方式；`--uninstall` 若还原失败则保留入口以便重试。
7. **异常静默降级只读**：探测失败或发现不一致时进入安全模式，停止一切合并，不弹窗；状态通过启动自愈、还原入口与能力自检页体现。
8. **诚实边界**：不承诺「强杀后用户零操作图标自动变回可见」（需常驻看门狗或 shell 扩展，与极轻/不注入冲突）。承诺的是文件完整 + 还原是一次幂等、随处可触发的操作。

## 2. 分层

安全层是地基，其余层都压在它上面，且不能绕过它。

| 层 | 职责 | 现状 |
|---|---|---|
| `core` | 纯逻辑，不 include Win32：数据模型、硬 guard、WAL 状态机、布局计算、能力分级决策 | **已实现 + 单测** |
| `shell` | Shell COM 适配：`IShellLink` / `IShellItemImageFactory` / `ShellExecuteEx` / `SHChangeNotify`、桌面 ListView 跨进程只读 + MSAA `accLocation`（消息带超时）、自有夹子项的单独位置设置、开始菜单入口的创建与白名单清理 | **已实现**（`IDropTarget` 拖出还原留 P1） |
| `hook` | `WH_MOUSE_LL` 监听、二跳事件投递、30s 健康检查重挂 | **已实现** |
| `ui` | Direct2D/DirectWrite 一次性渲染、DirectComposition 动画、Acrylic/圆角/主题 | **已实现**（需 D3D11→D2D device 链，见 ADR 0006） |
| `app` | 进程模型、启动自愈编排、真相源索引重建、合并主链路、还原与安装/卸载入口、能力自检输出、版本输出 | **已实现**（设置窗口留 P1，自检先走 `--status`） |
| 安全底座 | WAL 落盘/自愈、硬 guard、fail-closed 预检 | `core` 纯逻辑 + `shell`/`app` 落盘适配均已实现；core 故障注入矩阵、真实强杀 spike 与实机强杀回归已补（ADR 0007） |

P0 主链路：`hook` 二跳投递 → `app` 的 `DragDetector` + `DesktopProbe.HitTest`（MSAA
`accHitTest`/`get_accName`）→ `ShortcutSites` 收集可用图标矩形 → `MergeOverlay` 用 `RegisterDragDrop` 接收 `IDropTarget::Drop` → 35 毫秒后复核来源、落点与路径 →
`MergeEngine`（guard + 预检 → INTENT → 幂等步骤 → COMMIT）→ **新建独立夹子 `.lnk`** +
版本化 ico → 提交后为每个已消失的原桌面路径发送 `SHCNE_DELETE`（仅通知视图）。公共桌面原件加上隐藏和系统属性后，确认两位都已生效且系统未开启显示受保护文件时，也对该公共路径发单项 `SHCNE_DELETE`，180ms 后对每个变更的夹子发一次 `SHCNE_UPDATEITEM` → 单击/双击打开 `ui::Panel`。拖出还原走
WAL 反向 guard。`MoveOutOfHidden` 先在夹内清除隐藏和系统属性，再移入桌面根目录。移动失败则尝试恢复原属性，成功后对可见的目标路径发送 `SHCNE_CREATE`。剩 1 个成员自动解散，最后一个成员同样单项通知。见 ADR 0008。`--restore` 与主链路
同期上线；`--install` / `--uninstall` 与便携包内的 `install.cmd` / `restore.cmd` /
`uninstall.cmd` 提供不依赖命令行的等价入口。业务代码只读 `Capabilities`，不出现
Windows 版本分支。

常驻程序启动、合并提交和拖出（含自动解散）后延迟 350 毫秒核对公共快捷方式，30 秒健康检查也会安排核对。拖动、合并等待或面板打开期间推迟检查。通过 `IFolderView::Items(SVGIO_ALLVIEW)` 获取桌面实际显示项，以完整路径匹配隐藏清单。只有仍带隐藏和系统属性、仍显示在视图中的公共原件才补发单项移除通知。此时若同名个人副本在磁盘可见但视图缺失，且内容一致，才为个人路径补发创建通知。视图读取失败或发出通知时，1 秒后复查一次。此流程不改文件或清单，不调用 `--sync-shared`，也不覆盖用户显示受保护文件的选择。

`core` 不依赖 Win32 是刻意的可测性边界：贡献者不用实机、不用懂钩子也能跑单测、提改动。

## 3. 进程与资源模型

常驻监听进程使用消息循环。钩子线程记录鼠标按下和松开时的命中窗口，应用线程在 MSAA 查询前复核桌面命中。启动时图标预读线程完成一次任务即退出。**启动入口**是开始菜单 `LongDesktop`（或直接双击 exe），**运行标志**是右下角托盘的蓝色 3×3 图标：它挂在已有的 `HWND_MESSAGE` dispatch 窗口上（`Shell_NotifyIconW` + `NOTIFYICON_VERSION_4`），右键菜单可打开夹子 / 切换自启 / 看状态 / 退出，不新增可见窗口、线程或轮询；登录时任务栏未就绪则用 5 次有界重试与 `TaskbarCreated` 广播补挂。开机自启由用户显式开启，只写 HKCU Run。详见 ADR 0013。

**为安全性放宽「零定时器」**：30 秒级低频健康检查，兼做钩子重挂（`LowLevelHooksTimeout` 默认 300ms，超时第 11 次系统静默摘钩且应用无法感知）、journal 未完成意图检查、桌面不变量检查。一次唤醒只做几次句柄与文件检查。

## 4. 数据模型

`folders.json` 存 `%APPDATA%\LongDesktop\`，临时文件 + `MoveFileEx` 原子写 + `.bak`；除用户显式开启的 HKCU 自启值外不写注册表、不建镜像目录。模型刻意很薄：

```json
{
  "version": 1,
  "folders": [{
    "id": "f_dev",
    "name": "开发工具",
    "iconVersion": 7,
    "items": [
      { "id": "i1", "type": "lnk|exe|aumid|uri|file",
        "target": "...", "args": "", "workDir": "",
        "displayName": "", "iconHash": "", "slot": 0 }
    ],
    "sort": "manual|name|recent",
    "page": 0
  }]
}
```

夹子本身是一个**独立** `.lnk`（`target` = 自身 exe、`args` = `--clip <id>`），默认名「应用夹」，重名自动加 ` (2)`；`folderId` 由夹子路径派生，隐藏目录按 id 分文件夹。索引按 `.lnk` **内容**识别夹子、按**文件名**取 `name`，因此资源管理器 F2 / 面板内改名 / `--rename` 三种方式天然一致。**成员的实际文件与目录结构才是真相源**，上面的 JSON 只是索引。

## 5. 能力接口（适配性收敛点）

差异全部锁在四个接口里，业务代码只认 `Capabilities`，不认 Windows 版本：

| 接口 | 职责 | 分级 |
|---|---|---|
| `Backdrop` | 面板材质 | Win11 22621+：`DWMWA_SYSTEMBACKDROP_TYPE` 系统 Acrylic；其余：Direct2D 自绘磨砂底板或不透明底板 |
| `Shape` | 圆角与阴影 | Win11：`DWMWA_WINDOW_CORNER_PREFERENCE` + DWM 阴影；其余：D2D 位图 alpha 自绘圆角 |
| `Theme` | 深浅色、强调色、高对比度、字体 | 系统 API 读取；`Segoe UI Variable → Segoe UI` 自动回退 |
| `DesktopProbe` | 桌面 ListView 发现、MSAA 命中/名称/矩形跨进程只读，自有夹子项位置设置 | 探测失败 → 只读模式 / 完全不拦截 |
| `TrayIcon` / `Autostart` | 代码自绘托盘图标 + 右键菜单；HKCU Run 自启值（默认关、可撤销） | 任务栏未就绪 → 5 次有界重试 + `TaskbarCreated` 重建；自启失败 → 静默保持关闭 |

`DWMWA_SYSTEMBACKDROP_TYPE` 的最低支持客户端是 Win11 22621；新枚举自定义常量并做运行时 build 检查，不能静态依赖导致 Win10 加载失败。`WINVER`/`_WIN32_WINNT` 设为 0x0A00。跨进程读 explorer 的 ListView 要求**与 explorer 相同的原生架构**，因此 ARM64 原生构建留待 P1。

## 6. 交互与视觉规格

拖一个 `.lnk` 或 `.url` 到另一个快捷方式之上：两者一起成为成员，桌面新建独立夹子；第三个拖上去走同一链路变成「加入分组」；把成员从面板拖回桌面即还原，剩 1 个成员自动解散；真文件夹/普通文件/空白处完全不拦截。鼠标钩子不吞消息。生产模式只有 OLE 接管层能提交合并，鼠标松开事件只能触发普通点击或只读诊断。

透明接管层位于桌面上方、其他应用下方，命中区域由可合并项的矩形组成，预览窗本身允许点击穿透。单选、源路径、文件类型通过检查后才启用。进入与放下时都要求 `CF_HDROP` 只含原先按下的那个快捷方式。仅使用 `LINK` 或 `COPY` 向来源反馈，不请求资源管理器删除原件。取消、移出、遮挡、身份不符或缺少接管通知都不会提交。悬停时在内存中绘制两个图标的合并预览，遵守系统动画设置。

`DesktopProbe::ItemRect` 读取夹子的屏幕坐标，`MonitorFromRect` 确定目标显示器。面板宽高固定为工作区的 3/5。`LayoutZoom` 计算起始比例、缩放中心和覆盖起止位置的最小矩形。展开时，临时透明窗口与最终面板共享一张 DirectComposition 表面，180 毫秒内从图标位置放大至面板的最终位置。无法获取图标坐标时改为居中放大 150 毫秒。关闭时居中缩小并淡出 120 毫秒。动效由合成器执行，遵循系统动画开关。

常驻启动后延时 180 毫秒，在没有活动手势或面板时用独立的小型离屏表面预热图形设备与文字渲染。低优先级 STA 线程按主屏布局估算图标尺寸，最多预读 64 个成员。CPU 图标缓存按最近使用顺序淘汰，最多 64 张、合计 4 MiB。点击时按路径、修改时间和尺寸核验，未命中则按需提取。文件读取与 Shell 调用都在缓存锁外进行。

按下疑似夹子时准备图形设备；使用自绘磨砂背景时同步准备模糊图像，仅在位置尺寸匹配且不超过 300 毫秒时复用。松开后仍需通过桌面命中检查，`ReadForPanel` 复核夹子身份并重新枚举成员。取消时丢弃背景，关闭时释放窗口、表面和设备位图。图形设备最多空闲保留 60 秒。若设备失效，首次绘制允许重建并重试一次。

主窗口使用 `WS_EX_NOREDIRECTIONBITMAP`，只显示 DirectComposition 表面。原生 EDIT 子控件使用独立的 `WS_EX_LAYERED` 绘制输入框，避免 GDI 为面板创建整块不透明底图。`ui/panel.manifest` 声明分层子窗口所需的 Windows 兼容性。输入法组字期间交给原生控件处理选词。提交失败时保留选区和内容，并在页脚显示原因。

**面板布局与材质**　`LayoutApps` 同时提供绘制与鼠标命中的卡片边界，每行最多 5 个，每屏最多 4 行，末行居中，超过 20 个时纵向滚动。Direct2D 一次绘制冷色磨砂底板、渐变卡片及接触阴影。悬停、按压、改名、滚动或成员更新时重绘。桌面 1×1 夹子由 `WritePreviewIcon` 生成 256 像素的 32 位 ICO。夹子使用统一的冰蓝色圆角底板和弧形前盖，四边延伸到画布边缘。最多预览 4 个应用，按文件名顺序排成 2×2，少于 4 个时居中排布。编译时检查每个布局的绘制边界和左下角的系统箭头留空区域。

## 7. 构建约束

CMake 3.25+，`/MT` 静态链接 CRT，`CMAKE_SYSTEM_VERSION=10.0.26100.0`，`WINVER=0x0A00`，`/W4 /utf-8 /permissive-`，C++20，零第三方依赖。`cmd.exe` 在本机受限，构建走 CMake 原生调用。
