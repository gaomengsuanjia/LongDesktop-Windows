# ADR-0003：版本号图标绕开 Shell 图标缓存

- 状态：已验证（Win10 22H2 实机）
- 日期：2026-12-28
- 环境：Win10 Pro 22H2 build 19045.6466，x64
- 对应 spike：`spikes/spike3_icon_cache.cpp`

## 背景

夹子的 3×3 缩略图需要动态合成并即时生效。若 shell 缓存旧图标，用户会看到过期的夹子。设计采用「每次更新生成带版本号的新图标文件路径 + 改写 `.lnk` 的 iconLocation + `SHChangeNotify`」，本 spike 验证它是否真的即时生效。

## 实验

在 `build/spike-sandbox/icon` 下生成两个 32×32 / 32bpp ICO（v1 红、v7 蓝），用 `IShellLinkW` + `IPersistFile` 创建 `tools.lnk`（目标 `notepad.exe`），依次 `SetIconLocation` 到 v1 与 v7，每次 `Save` 后调用 `SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, ...)`，再用 `SHGetFileInfoW(SHGFI_ICON|SHGFI_LARGEICON)` 取图标并通过 `GetDIBits` 采样中心像素。不触碰真实桌面，不删除任何文件。

## 结果

```
after v1: center BGRA=(0,0,220,255)    [expect red]
after v7: center BGRA=(220,0,0,255)    [expect blue]
saved1=1 saved2=1 iconChanged=1
RESULT: PASS - versioned filename defeats icon cache immediately
```

## 结论与决策

缓存绕开策略成立，且不需要删除 `IconCache.db`、不需要重启 explorer。实现时：图标文件名带 `iconVersion`、改 `.lnk` 的 iconLocation、`SHChangeNotify` 通知刷新；旧版本 `.ico` 属自有产物，可在卸载时清理。夹子图标仍用 `IShellItemImageFactory::GetImage` 取得高质量成员缩略图，此 ADR 只解决「换图标即时可见」。

## 退路

若后续版本出现缓存滞后 → 组合 `SHChangeNotify` 的 `SHCNE_UPDATEITEM` / `SHCNE_ASSOCCHANGED`，或降低动态更新频率；仍不行则改为固定图标 + 展开面板内展示缩略图。
