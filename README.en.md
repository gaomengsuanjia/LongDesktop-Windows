<p align="center">
  <img src="docs/assets/longdesktop.png" alt="" width="72" height="72">
</p>

<h1 align="center">LongDesktop</h1>

<p align="center">
  <a href="README.md">简体中文</a> · <strong>English</strong>
</p>

<p align="center">
  <strong>Keep a whole group of apps in one Windows desktop icon.</strong>
</p>

<p align="center">
  <strong>v0.1.12</strong> · Windows x64 · <a href="LICENSE">MIT</a> · <a href="CHANGELOG.md">Changelog (中文)</a>
</p>

LongDesktop is an open-source shortcut organizer for Windows. Drag one desktop shortcut onto another and release when the blue preview appears to create a group. Keep WeChat, QQ and Tencent Meeting together in **Communication**, put Docker, Navicat and Postman in **Developer Tools**, or give your Steam games a group of their own.

The Developer Tools group in the demo holds **10 shortcuts**. Its desktop icon previews up to four apps so you can recognize the group at a glance. Click it to expand the group into a panel in the center of your screen. Click an app to launch it or the title to rename the group.

Want a shortcut back on your desktop? Drag it out of the panel and release. LongDesktop stores personal shortcuts in a hidden `.longdesktop` folder on your desktop. The apps stay where you installed them. To restore all your shortcuts at once, run `restore.cmd` from the portable package.

![Close the developer tools group, drag QQ onto WeChat, add Tencent Meeting, rename the group 通讯 (Communication), then drag the shortcuts back to the desktop](docs/assets/longdesktop.gif)

*This simulated Windows 10 desktop uses real app icons. LongDesktop renders the group icons and panels in Chinese. Drag out Tencent Meeting and QQ, and WeChat returns to the desktop automatically.*

## Quick start

1. Extract `LongDesktop-0.1.12-win-x64.zip` to a folder you plan to keep. The portable executable is unsigned and may trigger a Windows SmartScreen warning. Check the archive against the matching `.sha256` file before running it.
2. Double-click `LongDesktop.exe` as a regular user. Look for the blue nine-dot icon in the system tray. You may need to expand the hidden icons area.
3. Drag one desktop shortcut onto another. **Wait for the blue group preview before releasing the mouse button.** If Windows still shows “Open with”, press Esc to cancel so you don't launch the target app.

Run `install.cmd` if you want Start menu entries for LongDesktop, Restore Desktop and Uninstall. Starting with Windows is off by default. To enable it, right-click the tray icon and choose **开机自动启动**.

## Desktop controls

| Action | How it works |
| --- | --- |
| Create a group | Drag a shortcut onto another with the left mouse button and release when the preview appears. The default name is **应用夹** (“App group”). If the name is taken, LongDesktop adds a number. |
| Add a shortcut | Drag it onto an existing group and release when the preview appears. The desktop icon shows up to four apps. |
| Cancel a merge | Move away from the icon to keep dragging, or press Esc to cancel. |
| Open and launch | Click a group, then click an app. The panel shows up to 20 shortcuts at a time. Scroll to see more. |
| Rename | Click the title or press F2. Type up to 60 characters. Press Enter to save or Esc to cancel. |
| Restore a shortcut | Drag it outside the panel and release. If only one shortcut remains, LongDesktop returns it to the desktop and removes the group. |
| Close the panel | Press Esc or click outside. If you quit the tray app, double-click a group to open its panel. |

LongDesktop accepts Windows shortcuts (`.lnk`) and Internet shortcuts (`.url`), including those created by Steam. Use shortcuts you trust. Windows handles ordinary files, folders, multiple selections, drops on empty desktop space and drags started with Ctrl, Shift or Alt held down. LongDesktop skips a merge if it cannot distinguish shortcuts with the same name.

## Restore, upgrade or uninstall

- **Restore everything** with `restore.cmd`, the **还原桌面** (Restore Desktop) Start menu entry or `LongDesktop.exe --restore`. If a name is taken, the restored shortcut gets a numbered suffix to avoid overwriting the existing file.
- **Upgrade** by quitting LongDesktop from the tray and replacing `LongDesktop.exe` at its original path. Groups, Start menu entries and startup settings depend on that path. Run `LongDesktop.exe --refresh-icons` to update existing group icons. Restore your desktop before downgrading to a version without `.url` support.
- **Uninstall** with `uninstall.cmd`. Check that your shortcuts are back before deleting the extracted folder. Keep the desktop's `.longdesktop` directory intact.

> [!IMPORTANT]
> **Public Desktop shortcuts are shared by everyone on the PC.** LongDesktop stores a copy in the group and tries to mark the shared original as hidden and system. It may remain visible if permissions are insufficient or Explorer shows protected operating system files. Before restoring or uninstalling, back up `.longdesktop\shared-hidden.txt` on your desktop. If permissions change, LongDesktop may fail to undo the attributes and still try to delete this record. See the [recovery notes (中文)](SECURITY.md).

Personal shortcuts move into `.longdesktop\<group-id>\` on your desktop. The apps themselves stay where they are. LongDesktop stores its index, recovery journal and icons in `%APPDATA%\LongDesktop`. If an operation is interrupted, keep the hidden directory and logs, then restart LongDesktop to check recovery. Logs created with `--trace` can include local paths and interaction details. Remove personal information before sharing them.

## Compatibility

Tested on **Windows 10 22H2 x64**. With transparency enabled, Windows 10 uses a custom frosted background. Windows 11 22H2 and later use system Acrylic when available. **We haven’t tested LongDesktop on Windows 11 yet.** If desktop detection fails, Windows keeps control of drag and drop. See the [compatibility matrix (中文)](COMPATIBILITY.md).

## Build from source

Install Visual Studio 2022 Build Tools with the Desktop development with C++ workload, MSVC v143, Windows SDK 10.0.26100.0 and CMake 3.25 or later. To select another installed SDK, add `-DCMAKE_SYSTEM_VERSION=<version>` to the configure command.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The executable is at `build\app\Release\LongDesktop.exe`. Run `powershell -File packaging\make-release.ps1` to create the portable ZIP and SHA-256 checksum in `dist\`. The optional [diagnostic tools (中文)](spikes/README.md) are excluded by default. Some interact with the live desktop. Read the notes before running them.

<details>
<summary><strong>Command-line reference</strong></summary>

```text
LongDesktop.exe                    # Run a single instance in the system tray
LongDesktop.exe --install          # Create the three Start menu entries
LongDesktop.exe --uninstall        # Restore shortcuts and remove entries and startup settings
LongDesktop.exe --enable-autostart # Start at sign-in for this user via HKCU Run
LongDesktop.exe --disable-autostart # Remove only LongDesktop's own startup entry
LongDesktop.exe --restore          # Restore all groups to the desktop
LongDesktop.exe --version          # Print the version
LongDesktop.exe --dry-run          # Report potential merges while Windows handles drops
LongDesktop.exe --status           # Report system capabilities
LongDesktop.exe --refresh-icons    # Regenerate group icons
LongDesktop.exe --sync-shared      # Update hidden attributes for adopted public shortcuts
LongDesktop.exe --rename <id> <name> # Rename a group
LongDesktop.exe --clip <id>        # Open a group when the tray app is not running
LongDesktop.exe --panel-preview    # Display a test panel
LongDesktop.exe --probe-only       # Run diagnostics and exit
LongDesktop.exe --shortcut-dir <p> # Override the Start menu shortcut directory for testing
LongDesktop.exe --trace            # Append mouse, drag and merge events to trace.log
LongDesktop.exe --help             # Show command help
```

Command output is also written to `%APPDATA%\LongDesktop\last-output.txt`. The `--shortcut-dir` option takes an absolute path and is intended for testing Start menu entries.

</details>

## Developer documentation

The following documents are in Chinese.

- [Architecture and data model](ARCHITECTURE.md)
- [Compatibility and manual test checklist](COMPATIBILITY.md)
- [Safety, recovery and privacy](SECURITY.md)
- [Verification by version](docs/verification.md)
- [Architecture decisions](docs/adr/)

LongDesktop is available under the [MIT License](LICENSE).
