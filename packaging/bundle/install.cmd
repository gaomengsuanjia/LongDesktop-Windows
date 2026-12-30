@echo off
"%~dp0LongDesktop.exe" --install
echo.
echo Done. Start Menu folder "LongDesktop" now has: LongDesktop, Restore Desktop, Uninstall.
echo.
echo Start "LongDesktop" from the Start Menu. A blue 3x3 tray icon will appear
echo at the bottom right; right-click it to open clips, enable autostart or exit.
echo To start with Windows without the tray menu: "%~dp0LongDesktop.exe" --enable-autostart
pause
