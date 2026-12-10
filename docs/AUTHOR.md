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

## 适配自动表情

目标块显示 `loaded` 且网格、键名符合预期，说明导出数据已通过该目标的文件校验。准备自动表情用的形态键时，请选择局部表情由形态键表达的网格。整体头部、颈部和角色运动的蒙皮可以保留。同一网格同时接受原生局部表情骨骼和自动形态键驱动超出支持范围。

在面板的自动表情页，从已支持装备的 LOD 0 网格选择任意可用键，显式绑定至相应信号。一个信号可以绑定多个网格和部位的键。验证时可先设定一个非零手动值，确认信号驱动目标，并在关闭对应通道后核对该值和外观是否恢复。 [驱动条件](standards/FacialExpression.md#116-目标网格的表情驱动模式) · [面板绑定方法](../panel/README.md#自动表情)

## 安装和重载

首次安装、替换 MOD3（包括改变锁定键的烘焙结果）、增加或移除整个子网格目标时，完整退出游戏，将同次导出的已校验文件安装到游戏内对应的 `nativePC/pl/…` 目录，然后重新启动。

若只改动一个**已经加载**的子网格，且 MOD3 几何仍一致，先保留上一份 V4，在暂存目录重新导出、校验，再更新安装目录中的 V4。选中该目标，点击面板的 **重载当前子网格**。目录会重新读取，只更新请求块；同名键保留原权重，新键从零开始，兄弟目标仍沿用原预览。多个目标有改动时分别操作。成功后 API 客户端须重取该部位句柄并按名字选择键。读不到文件、块损坏、几何不符或超预算时，检查返回状态，保留上次成功的预览并修复后重试。[API 返回值](API.md)
