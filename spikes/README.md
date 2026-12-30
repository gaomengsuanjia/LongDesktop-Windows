# 诊断工具

这些程序用于单独复现实机问题。默认构建和 CTest 不会运行它们。普通构建与测试步骤见 [项目说明](../README.md)。

在项目根目录打开 PowerShell，按需编译某个工具。

```powershell
cmake -S . -B build-tools -G "Visual Studio 17 2022" -A x64 -DLD_BUILD_SPIKES=ON
cmake --build build-tools --config Release --target spike13_panel_snapshot
```

可执行文件位于 `build-tools\spikes\Release\`。请在独立测试目录中运行，使用专门的测试快捷方式。输出可能包含桌面截图、图标、窗口信息、个人路径和日志，分享前请检查内容。涉及桌面操作的工具建议在独立测试账户或虚拟机中使用。

## 图标与面板

| 参数 | 用途 |
| --- | --- |
| `spike12_icon_diagnosis <快捷方式路径> [...]` | 检查快捷方式图标来源 |
| `spike13_panel_snapshot [light/dark/edit] [成员目录] [标题] [数量]` | 生成浅色、深色或改名态的面板快照，第一项选填其中一种模式 |
| `spike14_member_icons [--dpi] <快捷方式路径> [...]` | 比较成员图标的提取结果 |
| `spike16_hidden_preview <成员目录> [数量]` | 从成员目录生成预览 |
| `spike17_shell_icon_paths <快捷方式路径> [--dpi]` | 对比 Shell 图标获取方式 |
| `spike18_uwp_icon <快捷方式路径>` | 核对 UWP 快捷方式图标信息 |
| `spike19_uwp_extract <快捷方式路径> <图标路径> [--dpi]` | 使用指定图标文件测试 UWP 图标提取 |
| `spike28_panel_zoom <成员目录> [--warm]` | 检查打开、缩放和标题编辑，可启用预热 |
| `spike29_merge_overlay [--check-desktop]` | 模拟 OLE 拖放，可额外检查桌面遮挡与图标命中 |

## 与真实桌面交互的工具

- `spike15_icon_refresh_probe --capture-only` 会截取当前桌面。`--test-clip <测试夹子文件名.lnk> [--old]` 会临时修改当前用户桌面上指定的 LongDesktop 夹子图标，再尝试恢复。请先备份测试夹子，避免中途退出。
- `spike21_clip_placement` 列出桌面图标位置。`--shared-view` 检查公共快捷方式的显示状态。`--set <索引> <x> <y>` 会移动真实的夹子图标。
- `spike25_panel_click` 可触发应用启动。`spike26_tray_control` 和 `spike27_dispatch_signal` 会操作托盘或发送菜单命令，可能改变开机启动设置或退出常驻程序。
- 其余工具涉及桌面视图读取、鼠标监听、图标缓存、渲染和恢复测试。请先读对应源码和[验证记录](../docs/verification.md)，避免批量运行。
