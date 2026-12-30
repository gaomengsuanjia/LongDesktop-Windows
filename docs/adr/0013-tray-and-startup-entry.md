# ADR 0013：托盘启动入口、可控开机自启与双击后备路径的生命周期

## 背景

用户开机后反馈：「这个是怎么启动的，开机自启动吗，我刚开机发现单击点不开夹子，只能双击展开夹子，并且点击应用无法启动，我希望如果工具已启动在电脑右下角工作栏有小图标，可以右键退出，然后我们的工具也要有明确的启动入口」。

实机诊断（2026-12-29 08:24 开机，08:35 检查）：

- `HKCU\...\Run` 里没有 LongDesktop，启动文件夹中也没有 LongDesktop，开始菜单 `Programs\LongDesktop` 不存在 → **从未运行过 `install.cmd`**，也没有任何自启入口；
- 没有 `LongDesktop.exe` 进程，`trace.log` 最后写入 01:07（开机前），开机后零事件；
- 于是单击桌面夹子 `.lnk` 只是 Windows 的选中（拦截 `verdict ACTIVATE` 的 `WH_MOUSE_LL` 钩子根本不在），双击才由 explorer 执行 `LongDesktop.exe --clip <id>` 直接打开面板；
- 更关键的是 `--clip` 这个一次性命令也被 `Run()` 的 else 分支挂上了 `kProbeOnlyTimer`（1500ms 后 `PostQuitMessage`），面板最多存在 1.5 秒就随进程消失，用户来不及点应用。

## 决策

### 1. 明确的启动入口（默认仍然手动）

`--install` / `install.cmd` 在 `%APPDATA%\Microsoft\Windows\Start Menu\Programs\LongDesktop\` 创建三个自有 `.lnk`：`LongDesktop`（启动常驻）、`还原桌面 Restore Desktop`、`卸载 Uninstall`。这只写当前用户开始菜单，不需要管理员权限；`IsOwnShortcut` 白名单保证不覆盖、不删除外来快捷方式。本轮已在真机执行 `--install`，`created=3`。

直接双击 `LongDesktop.exe` 也等价。常驻进程仍由 `Local\LongDesktopSingleton_v1` 互斥体保证单实例。

### 2. 托盘图标 + 右键退出

`shell::TrayIcon` 用 `Shell_NotifyIconW(NIM_ADD)` 把一个**代码自绘**的 32×32 冷蓝玻璃 3×3 点阵 HICON 挂到现有的 `HWND_MESSAGE` dispatch 窗口上：不新增可见窗口、不新增线程、不新增消息循环。

- `NIF_STATE` / `dwStateMask = NIS_HIDDEN` / `dwState = 0` 请求常驻显示；`NIM_SETVERSION` 设 `NOTIFYICON_VERSION_4`。
- **version 4 的回调格式**：`LOWORD(lParam)` 是事件（`WM_RBUTTONUP` / `WM_CONTEXTMENU` / `WM_LBUTTONDBLCLK`），`HIWORD(lParam)` 是图标 ID，`wParam` 是锚点坐标。早期把它读成整个 `lParam` 会静默丢失所有托盘事件。
- 右键菜单（`TPM_RETURNCMD`，无 `WM_COMMAND` 路由负担）：夹子列表（最多 12 个，直接打开面板）、「开机自动启动」勾选、「状态与启动入口」、「退出 LongDesktop」。左键双击打开第一个夹子；左键单击刻意无动作。
- 「退出」走 `PostQuitMessage(0)`，消息循环尾部 `tray_.Remove()` 发 `NIM_DELETE` 并 `DestroyIcon`，正常退出不留幽灵图标。
- 登录时任务栏可能尚未就绪：`kTrayRetryTimer` 有界重试 5 次（3s 间隔）+ 标准 `TaskbarCreated` 广播重建，绝不无限轮询。

**Windows 侧边界**：新托盘图标可能被系统折叠到 `^` 溢出区（用户可在任务栏设置里把它固定显示）。我们只发 `NIS_HIDDEN` 清除请求，**不改写 `IconStreams` 等用户托盘配置**，那属于系统设置而非程序数据。

### 3. 开机自启改为「显式可选、可撤销」的单一注册表写

新增 `shell::Autostart`：`HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 的唯一值 `LongDesktop` = `"<ExePath>"`。不写 HKLM、不建计划任务、不需要提权。

- 默认**关闭**；托盘菜单勾选或 `--enable-autostart` 才写，`--disable-autostart` / 菜单再次点击 / `--uninstall` 清除。
- fail-closed：只有值里的（可选引号包裹的）exe 前缀与当前 `ExePath()` 完全一致才算「我们的」，同名外来值一律保留并报错，绝不覆盖或删除。
- 这是项目**唯一**的注册表写；`--restore` 不碰它（还原桌面不注销程序），只有 `--uninstall` 清除。

用户在本轮明确选择「启用（推荐）」，故真机已写入并核对：注销/重启后会自动拉起常驻监听。

### 4. 双击后备路径的生命周期修复

- `kProbeOnlyTimer` 只给「不打开面板的一次性命令」；`--clip` / `--panel-preview` 由 `PanelCallbacks::onClosed` + `quitWhenPanelCloses_` 负责退出。
- 常驻实例已存在时，`--clip` 进程枚举 `LongDesktopDispatch_v1` 消息窗口、跳过自己的 `dispatch_` 找到别的进程窗口就立即退出，避免双击开出第二份面板。
- `Panel` 增加 2s 焦点宽限期，且 `GetForegroundWindow() == nullptr` 时不关闭：explorer 启动后备进程时会异步收回一次前台，或短暂把前台置空，原来这会在用户点击前把面板关掉。
- `onLaunch` 增加 `panel launch index=... ok=...` trace。

## 实机证据

```text
startup desktopProbe=0 safeMode=0 recovery=
hook-start running=1
tray add=1 autostart=1
hook-status installed=1
tray context menu clips=2 autostart=0
tray autostart want=1 ok=1
tray menu cmd=1002
tray exit requested
message-loop exit
clip command skipped: resident listener running
clip command id=f_example_c open=1
panel launch index=0 ok=1
```

- `spike25_panel_click` 向真实面板窗口投递点击，4 秒后面板仍在，`panel launch index=0 ok=1`（`ShellExecuteExW` 成功）。
- `spike27_dispatch_signal` 按 version-4 格式触发右键菜单，截图可见「状态与启动入口」「退出 LongDesktop」；`WM_COMMAND 100` 打开夹子、`1000` 切换自启、`1002` 干净退出。
- `spike26_tray_control` 用于定位托盘图标/溢出区；`spike24_tile_snapshot` 截到蓝色 3×3 图标与菜单。
- 自启 CLI 双向验证：`enabled` → 注册表值为 `"<安装目录>\LongDesktop.exe"` → `disabled` → 值不存在。

## 安全边界复核

| 项 | 结论 |
|---|---|
| 新增窗口 | 0 个可见窗口；托盘复用已有 `HWND_MESSAGE` dispatch 窗口 |
| 新增轮询 | 0；仅 5 次有界重试计时器 + `TaskbarCreated` 广播 |
| 文件移动 / WAL | 完全不变；本 ADR 不涉及桌面文件 |
| 注册表 | 唯一写：HKCU Run 值 `LongDesktop`，默认关、用户显式开启、可随时撤销、卸载清除 |
| 托盘显示位置 | 由 Windows 用户设置决定；不改写 `IconStreams` |
| 鼠标消息 | 仍不吞任何消息；托盘菜单是独立 UI，不经过钩子 |
