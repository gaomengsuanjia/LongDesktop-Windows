# ADR-0001：桌面 ListView 发现与跨进程只读

- 状态：已验证（Win10 22H2 实机）
- 日期：2026-12-28
- 环境：Win10 Pro 22H2 build 19045.6466，x64，MSVC 14.44.35207，SDK 10.0.26100.0，CMake 3.31.6
- 对应 spike：`spikes/spike1_listview_probe.cpp`

## 背景

方案依赖「不注入 explorer、只读地拿到桌面图标命中与位置」。需确认 `SysListView32` 可稳定发现、`OpenProcess` 权限够、`VirtualAllocEx` + `ReadProcessMemory` 的结构体语义可靠，以及与 explorer 的原生架构一致。

## 实验

`FindWindowW(L"Progman")` → `SHELLDLL_DefView` → `SysListView32`（失败再 `EnumWindows` 遍历 WorkerW）；`LVM_GETITEMCOUNT`（无需远程内存）；`OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|PROCESS_VM_OPERATION)`；在 explorer 进程内分配两个 64 字节查询缓冲区；`LVM_GETITEMPOSITION(0)` 与 `LVM_HITTEST(0,0)` 后读回结构体。不注入 DLL、不子类化、不改视图状态、不调用会改变 ListView 的消息。

## 结果

```
Progman=0x10208  DefView=0x1020C  SysListView32=0x1020E
explorer pid=12116, LVM_GETITEMCOUNT=71
OpenProcess: ok
explorer wow64=no, self wow64=no -> same architecture
LVM_GETITEMPOSITION(0): ok=1 rpm=1 bytes=8 pos=(17,2)
LVM_HITTEST(0,0): returned=-1 rpm=1 bytes=24 iItem=-1 flags=0x1
RESULT: PASS
```

`LVM_HITTEST` 在 (0,0) 返回 -1 / `LVHT_NOWHERE` 属预期（该点不在任何图标上），关键是 24 字节的 `LVHITTESTINFO` 能被完整读回，说明跨进程结构体布局与 thunk 正常。

## 结论与决策

路线可行，保持「不注入 explorer + 跨进程只读」。`core` 的 DesktopProbe 能力接口维持 Full / ReadOnly / Disabled 三档；架构一致性检查纳入探测事实。注意「只读」的精确定义：不改 shell 的视图/数据，但需要在其地址空间分配临时查询缓冲区（零初始化，连 `WriteProcessMemory` 都不需要）。

## 退路

发现失败或权限不足 → 静默降级只读（不拦截拖放）；若后续 Win11 版本层级结构有差异，增加版本探测与 WorkerW 遍历，仍失败则按既定退路不拦截。
