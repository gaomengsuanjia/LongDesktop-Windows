# ADR 0011：半透明幽灵图标与「拖出来两个图标」

## 现象（用户实测 + trace 证据）

用户反馈「拖进去外面的图标会降低透明度，再拖出来就有两个图标了，一个正常的一个半透明的」，截图中有两个同名图标 `示例应用`，左侧半透明、右侧正常。

以下为 `trace.log` 节选，已替换路径、应用名和夹子编号。

```
15791796 raw DOWN ... name=示例应用 path=          <- 公共桌面项，用户桌面无此名
15792437 verdict MERGE src=13 dst=62
15792437 public-item copied %PUBLIC%\Desktop\示例应用.lnk
                          -> %USERPROFILE%\Desktop\示例应用.lnk
15793000 public-item hidden %PUBLIC%\Desktop\示例应用.lnk
15793000 merge-result OK: joined f_example_b
15801484 extract OK: 示例应用.lnk -> Desktop; icon v9
```

`spike21_clip_placement` 在修复前列出了两项同名 `示例应用`（index 1 与 14）；`Get-Item -Force` 显示公共原件属性为 `Hidden, Archive`；资源管理器设置为 `Hidden=1`（显示隐藏文件）、`ShowSuperHidden=0`（隐藏受保护的操作系统文件）。

## 根因

ADR 0010 给共享原件只加了 `FILE_ATTRIBUTE_HIDDEN`。在 `Hidden=1` 的机器上，explorer **并不会隐藏**这类项，而是按「隐藏文件」渲染成**半透明图标**。于是：

1. 拖进去：副本进隐藏目录（不可见），公共原件变半透明幽灵留在桌面 → 「外面的图标会降低透明度」；
2. 拖出来：`ExtractMember` 把隐藏目录里的副本移回用户桌面（正常图标），而公共原件的 HIDDEN 位没有随拖出撤销（原本只在 `--restore` 里撤销）→ 「一个正常的一个半透明的两个图标」。

项目自身的 `Desktop\.longdesktop\` 用的是 `HIDDEN | SYSTEM`，在 `ShowSuperHidden=0` 下 explorer 完全不显示——这正是隐藏目录一直没在桌面露脸的原因。ADR 0010 漏了 SYSTEM 位，造成同类产物出现两种可见性语义。

## 决策

1. **隐藏掩码改为 `FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM`**，与隐藏目录一致；`HideSharedShortcut()` 只补缺的位（`kHideMask & ~attrs`）。
2. **清单升级为 `路径|我们加的位掩码`**（`shared-hidden.txt`），旧格式纯路径行按 `HIDDEN` 兼容读取。掩码解析后与 `kHideMask` 取交集，绝不信任清单里的其他位；`UnhideAllShared()` 只清 `entry.added` 记录的位，不误清文件原本就有的属性位。仍然 INTENT（原子写清单）→ APPLY（改属性），失败回滚清单。
3. `SyncSharedHidden()` 拆成两段：先把旧版 `HIDDEN`-only 清单项升级到完整掩码（先写清单再改属性），再按既有「字节完全相同的同名副本」判据登记新项；**用户已手动清掉我们加的位的项从清单移除，绝不重新隐藏**。`--sync-shared` 输出 `hidden X, upgraded Y` 两项计数。
4. **撤销策略不变**：拖出（extract / 自动解散）只动我们自己的副本，公共原件的可见性仍由 `--restore` / 卸载统一撤销，避免中途状态抖动；半透明幽灵消失后，拖出来就只剩一个正常图标。

## 验收实证

- 修复前 `spike21` 桌面项列表：`示例应用` 2 项、`公共应用 B` 1 项、`公共应用 A` 1 项（后两者为幽灵，副本在隐藏目录）。
- 运行一次 `--sync-shared`：`hidden 0, upgraded 3`；清单变成 3 行 `路径|6`（6 = HIDDEN|SYSTEM）；`Get-Item -Force` 确认三个公共原件均为 `Hidden, System, Archive`。
- 修复后 `spike21` 列表：`示例应用` 仅 1 项（用户桌面的正常副本），幽灵全部消失，两个自有夹子项不变。
- `--sync-shared` 连跑两次均为 `hidden 0, upgraded 0`（幂等）；零警告全量编译、`ctest 1/1`、core 107/0。

## 已知边界

- 若用户开启「显示受保护的操作系统文件」（`ShowSuperHidden=1`），explorer 仍会把 `HIDDEN|SYSTEM` 项画成半透明图标。这是系统级显示设置，程序不修改全局设置；此时可手动关闭该选项或用 `--restore` 完全撤销。
- `--restore` 会同时撤销公共原件的隐藏位并把用户桌面的副本留下，若此前已把共享项拖出到桌面，还原后桌面会出现两个**正常**的同名图标（公共原件 + 我们创建的字节一致副本）。程序不擅自删除桌面上的副本（那是用户可见文件），由用户自行取舍；这符合「成员 `.lnk` 永不删除」的安全不变量。
