# 用 Blender 导出并校验一件装备

## 安装 Blender 插件

安装[MHW-Model-Editor-BlendShape](https://github.com/Mi1ice/MHW-Model-Editor-BlendShape)。如果已启用原版 MHW Model Editor，先禁用原版。打开 **编辑 → 偏好设置 → 插件**，从右上角菜单选择 **从磁盘安装（Install from Disk）**，选中完整的 ZIP 文件。安装后确认插件列表中的 **MHW Model Editor - BlendShape** 已启用，版本为 **0.12.2**。如需沿用原版预设，请先备份并手动迁移。

## 设置形态键并联合导出

形态键选择方式使用了[RE-Mesh-Editor-BlendShape](https://github.com/Dimcirui/RE-Mesh-Editor-BlendShape)风格。

1. 打开已有的装备工程，或通过 **文件 → 导入 → MHW Model Editor → MHW MOD3** 导入装备。为需要形变的 LOD 0 网格添加有名称的相对形态键。要在游戏里调节的键须直接相对 `Basis`。
2. 选中网格，在 **网格数据属性（绿色三角）→ 形态键** 中用 Blender 原生勾选框和锁设置每个键。从旧版插件升级时，首次导出前在这里重新核对各键状态。

   | 形态键状态 | 导出结果 |
   | --- | --- |
   | 取消勾选（静音） | 完全跳过。锁定且静音的键也跳过。 |
   | 勾选且未锁定的普通键 | 按权重 1 采样为 `.mhwishape` 中的独立通道，滑块可留在预览值。 |
   | 勾选且锁定 | 按导出帧的实际权重烘焙进 MOD3 基础外形。独立通道的位移以烘焙后的外形为基准。 |
   | 名称以 `DUMMY_` 开头 | 勾选且未锁定时仅供预览。勾选且锁定时仍会烘焙。 |

3. 打开 **文件 → 导出 → MHW Model Editor → MHW MOD3**，选择目标装备集合，勾选 **同时导出装备形态键（Export Equipment Shape Keys）**，导出到暂存目录。成功后保存 `.blend`，供下次覆盖导出同名文件。
4. 每个 MOD3 配一份同基名的 V4 `.mhwishape`。有独立通道的 LOD 0 子网格各占一个块，序号可以不连续。如果整件装备没有独立通道，保持联合导出开启，导出零块 V4 并用它替换旧文件。

例如将女性 004 头部导出至以下暂存结构。两个文件名中的 `f_helm004_0000` 必须相同。

```text
staging/
  nativePC/pl/f_equip/pl004_0000/helm/mod/
    f_helm004_0000.mod3
    f_helm004_0000.mhwishape
```

## 用正式校验器核对

下载 SDK ZIP 并解压到游戏外。[下载 v0.1.0-alpha SDK](https://github.com/Mi1ice/MHWI-BlendShape/releases/download/v0.1.0-alpha/MHWI-BlendShape-v0.1.0-alpha-sdk.zip)

从 SDK 根目录打开 PowerShell，并在该目录下准备 `staging`。先扫描整个安装树，再查询目标块。两次调用后分别查看退出码。

```powershell
.\tools\check_equipment_shapes.exe .\staging\nativePC
$LASTEXITCODE
.\tools\check_equipment_shapes.exe .\staging\nativePC --mesh pl/f_equip/pl004_0000/helm/mod/f_helm004_0000.mod3 0
$LASTEXITCODE
```

全量输出应含预期模型、LOD 0 序号、顶点数和导出为独立通道的键名。单目标查询应为 `loaded`，两次退出码均应为 0。空目录或没有配置的目标也可能返回 0，须同时核对输出。没有独立通道时应确认零块 V4 确已生成、扫描结果中没有该模型的目标行，查询原先配置的子网格时应显示 `unconfigured`。发现不匹配时核对同次导出的 MOD3；发现独立 V3 时先确认文件归属，从原工程重新联合导出并手动移走旧 V3。运行时跳过独立 V3，校验器会报告路径并返回非零，健康 V4 仍会列出。

## 安装和重载

首次安装、替换 MOD3（包括改变锁定键的烘焙结果）、增加或移除整个子网格目标时，完整退出游戏，将同次导出的已校验文件安装到游戏内对应的 `nativePC/pl/…` 目录，然后重新启动。

只改动**已经加载**的子网格形态键且 MOD3 几何未变时，先备份上一份 V4，在暂存目录重新导出并校验，再覆盖安装目录中的 V4。在「装备形态键」页选择部位，点击 **重载形态键**。

- 选择「全部子网格」时，面板依次重载当前部位已加载形态键的所有子网格。名称搜索和「只显示非0」不会缩小重载范围。
- 选择具体子网格时，只更新这一项。需要单独验证某个目标时可用此方式。
- 成功项按同名键保留权重。新键从零开始，面板会为有手动配置的键恢复配置值。部分失败时，成功项已更新，失败项保留原预览和权重。检查文件、几何及预算后重试。

直接调用 API 时，每次成功重载都会使该部位的旧句柄失效。继续操作前须重新获取句柄并按键名定位。[API 返回值](API.md)

## 绘制诊断日志

如果校验器能找到目标键，面板调权后外形却没有变化，可临时开启 Runtime 日志。先退出游戏并保持 Steam 运行，在游戏根目录打开 PowerShell，执行以下命令。

```powershell
$log = Join-Path $env:TEMP ("MHWI-BlendShape-{0}.log" -f (Get-Date -Format yyyyMMdd-HHmmss-fff))
$previous = $env:MHWI_OBSERVER_LOG
try {
    $env:MHWI_OBSERVER_LOG = $log
    Start-Process -FilePath .\MonsterHunterWorld.exe -WorkingDirectory $PWD.Path
} finally {
    $env:MHWI_OBSERVER_LOG = $previous
}
$log
```

Runtime 只在启动时读取 `MHWI_OBSERVER_LOG`，默认关闭。上面的命令打印本次日志路径，并恢复当前终端的原设置。若没有生成文件，请确认游戏已完全退出后再从此窗口启动，并检查 Runtime 是否加载。自定路径时请使用已有的可写目录，同名文件会被覆盖。完整日志增长较快，可能包含进程地址等信息，建议短时复现并只分享相关行。

调节目标键并保持几秒，退出游戏后在同一窗口执行 `Select-String -LiteralPath $log -Pattern 'draw_skipped'`。按 `part` 和 `lod0` 找到对应部位与子网格，再看 `reason`。

| 原因 | 含义 |
| --- | --- |
| `unsupported_pipeline` | 绘制管线或绑定布局不在支持范围内。可对照顶点着色器摘要 `vs`、渲染目标数 `rt`、深度格式 `dsv`、`depth_write` 和 `depth_func`。 |
| `pipeline_metadata_missing` / `unsupported_position_layout` | 缺少管线信息，或顶点位置布局不受支持。 |
| `unverified_root` | 无法确认模型根参数。比较 `pso_slot` 和 `bound_slot`，其中 `-1` 表示未知。 |
| `ambiguous_draw` / `owner_mismatch` | 无法唯一确定绘制，或无法确认绘制属于当前目标。 |
| `weight_slots_exhausted` / `fence_unavailable` | 暂无可复用的权重槽，或无法确认 GPU 完成进度。 |

`draw_skipped` 每 120 帧采样一次，同一帧可有多条。它只覆盖已匹配几何且收到调权请求的部分跳过原因，已识别的 D16 阴影不记录。字段取决于可用信息。`requested=1` 仅表示收到过请求，零权重也可能出现。没有记录也不能证明画面已形变。
