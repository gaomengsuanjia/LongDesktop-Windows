# ADR-0004：系统材质、圆角与 DirectComposition 能力

- 状态：Win10 降级档已验证；Win11 完整档待实机验证
- 日期：2026-12-28
- 环境：Win10 Pro 22H2 build 19045.6466，x64
- 对应 spike：`spikes/spike4_acrylic_dcomp.cpp`

## 背景

「半透明 + 平滑动画 + 贴合 Windows 风格」要求材质交给 DWM、动画交给 GPU 合成。需确认本机哪些文档化 API 可用，从而验证能力分级是否必要以及纯色半透明退路是否成立。

## 实验

创建一个 `WS_EX_TOOLWINDOW|WS_EX_LAYERED|WS_EX_NOACTIVATE` 的 400×300 弹出窗口，停留 900ms 后自动销毁；依次尝试 `DwmSetWindowAttribute(DWMWA_SYSTEMBACKDROP_TYPE=38, DWMSBT_TRANSIENTWINDOW=3)`、`DWMWA_WINDOW_CORNER_PREFERENCE=33`、`SetLayeredWindowAttributes(alpha=200)`、`D2D1CreateFactory`、`DCompositionCreateDevice` + `CreateTargetForHwnd` + `CreateVisual` + `Commit`。

## 结果

```
build 19045 (< 22621) -> backdrop expected unavailable
DwmIsCompositionEnabled: enabled=1
D2D1CreateFactory: hr=0x00000000
DCompositionCreateDevice: hr=0x00000000
DWMWA_SYSTEMBACKDROP_TYPE(acrylic): hr=0x80070057 -> NOT supported
DWMWA_WINDOW_CORNER_PREFERENCE(round): hr=0x80070057 -> NOT supported
SetLayeredWindowAttributes(alpha=200): 1
CreateTargetForHwnd / CreateVisual / Commit: hr=0x00000000
RESULT: PASS - backdrop=fallback needed, corners=d2d self-drawn needed,
                dcomp-animation=available
```

两个新属性都返回 `E_INVALIDARG`，说明传入不认识的属性只是安全失败，**不会导致 Win10 加载失败**，运行时探测 + 自定义常量的做法成立。

## 结论与决策

能力分级不是可选项而是实测必需：Win10 必须走 `WS_EX_LAYERED` 固定 alpha 半透明纯色底板 + D2D 自绘圆角；Win11 22621+ 才用系统 Acrylic 与 DWM 圆角。Direct2D / DirectComposition 在 Win10 上完整可用，因此「一次性渲染成位图 + GPU 合成动画」（160ms 展开 / 120ms 关闭，CPU 不逐帧绘制）在两版都能实现。

**Win11 22H2+ 的系统 Acrylic 完整档在本机无法实机验证**，需在 Win11 环境复跑本 spike；在此之前 `COMPATIBILITY.md` 与发布说明必须如实标注。

## 退路

高对比度 / 透明效果关 / 动效关 → 不透明系统色底板 + 瞬时显示；DComp 创建失败 → 退化为无动画的静态面板，不影响功能。
