# ADR-0002：WH_MOUSE_LL 钩子路径

- 状态：钩子机制已验证；「拖 A 落到 B」判定待实机交互验证
- 日期：2026-12-28
- 环境：Win10 Pro 22H2 build 19045.6466，x64
- 对应 spike：`spikes/spike2_hook_drag.cpp`

## 背景

要求「拖一个快捷方式到另一个之上即合并」必须在场监听；又要不注入 explorer、不吞鼠标消息、不造成全局输入延迟。需确认低级钩子可在本会话安装/卸载，回调只在设置钩子的线程执行。

## 实验

`SetWindowsHookExW(WH_MOUSE_LL, cb, GetModuleHandleW(nullptr), 0)`，回调只做 `wParam` 比较 + 计数器，末尾无条件 `CallNextHookEx`；主线程专用消息循环；监听 5 秒后 `UnhookWindowsHookEx`。读取 `HKCU\Control Panel\Desktop\LowLevelHooksTimeout`。

## 结果

```
LowLevelHooksTimeout: 25000 ms
SetWindowsHookEx(WH_MOUSE_LL): ok
callback events: total=7 down=0 up=0 move=7
UnhookWindowsHookEx: ok
RESULT: PASS - hook installed/uninstalled cleanly; live input observed
```

**实测环境事实**：本机 `LowLevelHooksTimeout` 为 25000 ms，不是设计文档假定的 300 ms 默认值（可能被其他软件改过）。不能依赖这个宽松值，实现仍按默认 300 ms 约束回调。

## 结论与决策

低级钩子路径成立：不需要把 DLL 注入 explorer，不需要子类化桌面 ListView；回调极简、消息不吞。**但本 spike 只验证了钩子机制，没有验证「区分拖 A 落到 B、且不破坏 OLE 拖放状态机」**——那需要真实交互桌面里做拖放，当前自动化环境无法产生该输入。

保持设计：钩子线程专用消息循环、回调只做一次 `wParam` 判断和一次 `WindowFromPoint` 后异步投递；30 秒级健康检查负责钩子重挂、journal 检查与不变量检查（因为超时第 11 次系统静默摘钩且应用无法感知）。

## 退路

交互验证若证明事后变换会破坏 OLE 拖放状态机 → 改为显式「右键合并」入口；钩子不可用 → 同样退到右键合并。
