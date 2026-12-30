# ADR 0006：四个适配层与 P0 主链路的运行验证结论

- 状态：已实现并在 Win10 22H2 (19045.6466) 实机验证
- 日期：2026-12-28
- 关联：ADR 0001–0005、ARCHITECTURE.md、COMPATIBILITY.md

## 背景

按既定顺序实现 `shell` / `hook` / `ui` / `app` 四个薄适配层，以及 P0 主链路
（钩子监听 → 拖放合并判定 → 夹子图标 → 单击居中展开）与「还原桌面」入口。
本 ADR 记录**运行验证抓到的问题**和由实测数据引出的决策，不重复设计总纲。

## 实现结构

| 层 | 文件 | 职责 |
|---|---|---|
| `core` | `drag.h/.cpp` | 纯逻辑「拖 A 落 B / 单击激活」状态机，可单测 |
| `shell` | `paths` `desktop_fs` `sha256` `desktop_probe` `shell_link` `icon_writer` `wal_disk` `launcher` | 系统 API 适配，全部跨进程 ListView 消息带 120ms 超时 |
| `hook` | `mouse_hook` | `WH_MOUSE_LL` 专用线程，回调只 PostThreadMessage，二跳只 PostMessage，30s 重挂 |
| `ui` | `capability_probe` `renderer` `panel` | 能力探测、D2D 一次性渲染、DComp 动画、居中 3/5 面板 |
| `app` | `context` `index` `merge_flow` `restore_flow` `application` | 启动自愈、单实例、真相源索引重建、合并主链路、还原入口 |

主链路关键点：`ItemText` → 桌面 `.lnk` 路径 → `CheckMergeBatch`（hard guard + fail-closed
预检）→ `MakeMergePlan` → INTENT 落盘（原子替换 + `FlushFileBuffers`）→ 幂等步骤
（移入隐藏目录 / 创建夹子 / 生成版本化 ico 并改 iconLocation）→ COMMIT → 清 journal
→ 重建索引 → `SHChangeNotify`。任一步失败保留 journal 交启动自愈，不依赖退出回调。

## 抓到并修掉的四个问题

### 1. `WM_NCCREATE` 时的空 HWND（阻塞级）

`Application` 的 message-only dispatch 窗口与 `Panel` 窗口都在 `WM_NCCREATE` 期间
调用 `DefWindowProcW(memberHwnd, ...)`，但 `CreateWindowExW` 尚未返回，成员仍是
`nullptr` → 窗口创建失败，常驻进程退出码 1。修法：在 `WM_NCCREATE` 分支里从
`CREATESTRUCTW::lpCreateParams` 取回 `this`，**提前发布窗口句柄**再做默认处理。

### 2. 受管策略启发式误判（阻塞级）

初版把 `HKLM\...\PolicyManager\current\device` 键存在视为"企业受管"，而普通 Win10
上该键就存在 → `desktopProbe=disabled` + `safeMode=on`，主链路被静默禁用。改为只认
明确的 `NoDesktop` 策略值；其余受管限制仍由 ListView 发现、`OpenProcess`、journal
可写性、钩子安装四道探测 fail-closed 兜住。修后 `--status` 显示 `desktop probe: full /
safe mode: off`。

### 3. DComp 设备链不成立（阻塞级）

`IDCompositionDevice::CreateSurface` 在 `DCompositionCreateDevice(nullptr, ...)` 创建的
设备上返回 **0x8000000E (E_ILLEGAL_METHOD_CALL)**，四种 alphaMode 组合全失败
（spike6）。spike7 证实官方文档要求的链路可用：
`D3D11CreateDevice(BGRA_SUPPORT)` → `IDXGIDevice` → `D2D1CreateDevice` →
`DCompositionCreateDevice2` → `CreateSurface` → `BeginDraw(ID2D1DeviceContext)`。
面板已改走此链；硬件 D3D 失败时回退 WARP。

### 4. hover 重绘重复提取图标（性能）

初版 `Redraw` 里逐个调用 `IShellItemImageFactory`，鼠标滑过网格会反复提取 20+ 个
图标。改为 `Renderer::PrepareIcons()` 在面板打开时一次性提取并缓存，hover / 滚动
重绘只读缓存，动画期间完全不重绘。

### 附带修正：core 索引模型

`ValidateStore` 原先用 `GridCapacity()`(20) 限制 `slot`，与"超出 20 个纵向滚动"
冲突。新增 `kMaxFolderItems = 256`，`slot` 定义为分组内顺序而非可见网格位置，
单测相应更新（67 项断言通过）。

## 实测数据（Win10 22H2 19045.6466, x64, MSVC 14.44 + SDK 26100）

| 项 | 实测 | 设计目标 | 结论 |
|---|---|---|---|
| `LongDesktop.exe` 体积 | 393,216 B (384 KB) | < 1 MB | 达标 |
| 运行期 DLL | USER32/SHELL32/ole32/GDI32/dwmapi/SHLWAPI/d2d1/DWrite/dcomp/KERNEL32/ADVAPI32 | 仅系统 DLL | 达标（无 VC++ 运行库） |
| 常驻空闲私有内存 | 3.25 MB | < 4 MB | **达标** |
| 常驻空闲工作集 | 14.05 MB | — | 系统 DLL 共享页 |
| 面板打开（23 项真实图标）私有内存 | **102.3 MB** | < 20 MB | **超标约 5 倍** |
| 面板打开工作集 | 75.89 MB | — | 随面板销毁释放 |
| 面板占位项、无图标提取 | 60.77 MB | < 20 MB | 设备链本身开销 |
| `--status` 档位 | layered alpha solid / d2d self-drawn / gpu composited / full / safe off | Win10 降级档 | 符合预期 |
| 强杀 dry-run 进程后桌面文件数 | 46 → 46，隐藏目录不存在 | 零影响 | 符合安全不变量 |

**诚实结论**：空闲常驻完全达标，但 DirectComposition 动画的 D3D11/D2D 设备链让
面板展开期间的私有内存达到约 102 MB，远超既定峰值预算。该开销只在面板存在期间
出现，关闭即释放，不违背"不成为常驻性能负担"的核心诉求，但**不能宣称峰值达标**。

P1 优化候选（未实现，需实测后决策）：
1. 跨多次展开复用/共享 D2D device，避免反复创建销毁；
2. 改用 `IDCompositionDevice::CreateSurfaceFromHwnd` 或系统 `AnimateWindow` 动画，
   绕开 D3D11 device；
3. 缩小 composition surface 或用视觉缩放替代全尺寸 surface。

## 已验证 / 未验证

**已实机验证**：编译零警告 + ctest 通过；`--help` / `--status` / `--restore`（空操作）；
`--dry-run` 常驻存活、钩子安装、强杀后桌面不变；`--panel-preview` 打开居中面板、
D2D 绘制 23 项真实图标、DComp 动画提交、2.5s 后自动关闭并干净退出；核心单测
覆盖拖拽阈值、误触、无效 item、guard、WAL 恢复与能力分级。

**仍未验证**：
- 「拖 A 落 B」的真实交互判定与事后变换不破坏 OLE 拖放状态机（需人在桌面拖拽）；
- Win11 22621+ 的系统 Acrylic 完整档；
- 160/120ms 动画的主观平滑度与多显示器 / DPI / 虚拟桌面行为；
- 真实桌面上的合并中途强杀、JSON 截断、卸载中断等故障注入。ADR 0007 已在**沙箱**补上真实 `TerminateProcess` 强杀与 core 故障注入矩阵，并修掉启动自愈路径的 guard 缺口；真实桌面上的注入仍留 P1。

这些沿用 ADR 0002、0004、0005 的既定退路：交互判定不成立改右键合并入口；
完整档无法验证则在 COMPATIBILITY.md 如实标注；异常一律静默降级只读。
