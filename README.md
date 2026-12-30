<p align="center">
  <img src="docs/assets/longdesktop.png" alt="" width="72" height="72">
</p>

<h1 align="center">LongDesktop</h1>

<p align="center">
  <strong>简体中文</strong> · <a href="README.en.md">English</a>
</p>

<p align="center">
  <strong>一组常用应用，只占一个 Windows 桌面图标位。</strong>
</p>

<p align="center">
  <strong>v0.1.12</strong> · Windows x64 · <a href="LICENSE">MIT</a> · <a href="CHANGELOG.md">更新记录</a>
</p>

LongDesktop 是一款开源的 Windows 桌面快捷方式整理工具。把一个快捷方式拖到另一个图标上，看到冰蓝色预览后松手，就能创建一个「夹子」。你可以把微信、QQ 和腾讯会议放进「通讯」，把 Docker、Navicat 和 Postman 放进「开发工具」，也可以给 Steam 游戏单独建一个夹子。

下方演示里的「开发工具」收纳了 **10 个快捷方式**。收起时，夹子封面最多显示 4 个应用图标，方便你一眼认出这组工具。单击夹子，面板会从图标处放大到屏幕中央，显示整组应用。点一下应用就能启动，点标题可以改名。

想把某个应用放回桌面？把它拖到面板外松手即可。LongDesktop 将个人快捷方式保存在桌面的隐藏目录 `.longdesktop` 中，应用本身仍在原来的安装位置。需要全部还原时，运行便携包里的 `restore.cmd`。

![关闭「开发工具」夹子，将 QQ 拖到微信上，加入腾讯会议，改名为「通讯」，再将快捷方式拖回桌面](docs/assets/longdesktop.gif)

*演示在模拟的 Windows 10 桌面上使用真实应用图标，夹子封面和面板由 LongDesktop 渲染。拖出腾讯会议和 QQ 后，最后一个成员微信会自动回到桌面。*

## 快速开始

1. 将 `LongDesktop-0.1.12-win-x64.zip` 解压到固定目录。便携版未签名，Windows SmartScreen 可能提示。建议先用同版本的 `.sha256` 文件核验下载包。
2. 以普通用户身份双击 `LongDesktop.exe`。看到托盘中的蓝色九宫格图标就可以开始了。如果没看到，请展开任务栏右下角的隐藏图标区。
3. 把一个快捷方式拖到另一个图标上，**看到冰蓝色合并预览后再松手**。如果仍显示「用某应用打开」，请按 Esc 取消，以免启动该应用。

如需开始菜单入口，运行 `install.cmd`。它会添加 LongDesktop、还原桌面、卸载三个入口。默认不开机启动，右键单击托盘图标可开启「开机自动启动」。

## 桌面操作

| 想做什么 | 操作方法 |
| --- | --- |
| 新建夹子 | 用鼠标左键将一个快捷方式拖到另一个图标上，出现预览后松手。新夹子默认叫「应用夹」，重名时自动编号。 |
| 继续添加 | 拖到已有夹子上，看到预览后松手。封面最多显示 4 个应用。 |
| 取消合并 | 移出目标图标继续拖动，或按 Esc 取消。 |
| 展开和启动 | 单击夹子，再单击要启动的应用。每屏最多显示 20 项，滚动可查看更多。 |
| 改名 | 点击标题或按 F2，输入新名称。按回车保存，按 Esc 取消。名称最长 60 个字符。 |
| 拖出还原 | 把成员拖到面板外松手。若只剩 1 个成员，夹子自动解散，最后一个成员也会还原。 |
| 关闭面板 | 按 Esc 或单击面板外。退出常驻程序后仍可双击夹子打开后备面板。 |

支持 Windows 快捷方式（`.lnk`）和 Steam 等应用创建的 Internet 快捷方式（`.url`）。请只收纳来源可信的快捷方式。普通文件、文件夹、多选、拖到空白处以及按住 Ctrl、Shift 或 Alt 开始的拖放由 Windows 处理。程序无法区分同名快捷方式时会跳过合并。

## 还原、升级与卸载

- **全部还原**　运行 `restore.cmd`、开始菜单中的「还原桌面」或 `LongDesktop.exe --restore`。遇到同名文件时自动编号，避免覆盖。
- **升级**　从托盘退出程序，再将新版 `LongDesktop.exe` 放回原路径。夹子、开始菜单和自启项都依赖该路径。如需更新封面，运行 `LongDesktop.exe --refresh-icons`。退回不支持 `.url` 的早期版本前，请先还原桌面。
- **卸载**　运行 `uninstall.cmd`，确认快捷方式都已还原后再删除解压目录。不要直接删除桌面下的 `.longdesktop`。

> [!IMPORTANT]
> **公共桌面的快捷方式会影响同机其他账户。** 收纳时，夹子保存一份副本，程序尝试为公共原件添加隐藏和系统属性。权限不足或系统设置为显示受保护文件时，原件可能仍可见。还原或卸载前建议备份桌面下的 `.longdesktop\shared-hidden.txt`。如果权限发生变化，程序可能无法撤销属性，仍会尝试删除清单。详见[安全与还原说明](SECURITY.md)。

个人快捷方式收在桌面下的 `.longdesktop\<夹子编号>\`，应用本体保留在原处。索引、恢复日志和图标存放在 `%APPDATA%\LongDesktop`。若操作意外中断，请保留隐藏目录和日志，重新启动程序后再检查。使用 `--trace` 时，本地日志会包含路径与交互信息，分享前请先脱敏。

## 系统兼容性

已在 **Windows 10 22H2 x64** 上测试。启用透明效果时，Windows 10 使用自绘磨砂背景，Windows 11 22H2 及以上在系统支持时使用 Acrylic。**Windows 11 尚未实机验证。** 桌面探测失败时，程序会停用拖放接管。详见[兼容性矩阵](COMPATIBILITY.md)。

## 从源码构建

需要 Visual Studio 2022 Build Tools 的 C++ 桌面开发组件、MSVC v143、Windows SDK 10.0.26100.0 和 CMake 3.25 以上版本。使用其他已安装的 SDK 时，可在配置命令中指定 `-DCMAKE_SYSTEM_VERSION=<版本号>`。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

可执行文件位于 `build\app\Release\LongDesktop.exe`。如要生成便携包和 SHA-256 校验文件，运行 `powershell -File packaging\make-release.ps1`，输出在 `dist\`。可选的[诊断工具](spikes/README.md)默认不构建，部分工具会操作当前桌面，请先查看用途。

<details>
<summary><strong>命令行参考</strong></summary>

```text
LongDesktop.exe                    # 常驻监听（单实例、托盘图标、无可见窗口）
LongDesktop.exe --install           # 创建开始菜单三个入口（等价于 install.cmd）
LongDesktop.exe --uninstall         # 先还原桌面、再删入口与自启值（等价于 uninstall.cmd）
LongDesktop.exe --enable-autostart  # 为当前用户开启自启，写入 HKCU Run
LongDesktop.exe --disable-autostart # 取消开机自启（外来同名值一律保留）
LongDesktop.exe --restore           # 还原桌面（等价于 restore.cmd，可重复执行）
LongDesktop.exe --version           # 输出版本
LongDesktop.exe --dry-run           # 仅报告合并意图，拖放仍由 Windows 处理
LongDesktop.exe --status            # 能力自检诊断文本（同时写 %APPDATA%\LongDesktop\last-output.txt）
LongDesktop.exe --refresh-icons     # 只重建自有夹子的图标（升级换设计时用）
LongDesktop.exe --sync-shared       # 补齐/升级公共桌面项隐藏位（可重复、幂等）
LongDesktop.exe --rename <id> <名字>  # 给自有夹子改名（只移动夹子 .lnk）
LongDesktop.exe --clip <id>         # 双击夹子 .lnk 时的兜底展开
LongDesktop.exe --panel-preview     # 打开测试面板，验证渲染与动画
LongDesktop.exe --probe-only        # 只探测并输出诊断，随后退出
LongDesktop.exe --shortcut-dir <p>  # 指定安装或卸载时的开始菜单目录（绝对路径）
LongDesktop.exe --trace             # 将鼠标、拖放和合并事件追加到 trace.log
LongDesktop.exe --help              # 完整帮助
```

命令行的文本输出也会写入 `%APPDATA%\LongDesktop\last-output.txt`，便于无控制台窗口时查看。`--shortcut-dir` 只用于沙箱验证快捷方式创建，日常使用不需要。

</details>

## 开发文档

- [架构与数据模型](ARCHITECTURE.md)
- [系统兼容性与实机测试清单](COMPATIBILITY.md)
- [安全边界、恢复和隐私](SECURITY.md)
- [版本验证记录](docs/verification.md)
- [架构决策记录](docs/adr/)

本项目采用 [MIT 许可证](LICENSE)。
