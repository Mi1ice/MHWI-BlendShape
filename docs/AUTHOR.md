# 用 Blender 导出并校验一件装备

1. 安装[MHW-Model-Editor-BlendShape](https://github.com/Mi1ice/MHW-Model-Editor-BlendShape)。在 Blender 偏好设置的扩展菜单选择 **Install from Disk**，选择在最新Release下载的 `.zip` 文件并启用。若安装了原版MHW-Model-Editor，请禁用。原版预设不会保留，需一并迁移。
2. 选择需导出的形态键。为目标装备集合中的 LOD 0 网格选择有名字的形态键，每个选中的键须直接相对 `Basis`。选中网格对象，在 **网格数据属性（绿色三角）→ 装备形态键导出选择** 中逐键勾选。
3. 联合导出mod3与mhwishape。选择 **文件 → 导出 → MHW MOD3**，选中装备集合，勾选 **同时导出装备形态键**。每个 MOD3 配一份同基名 V4；每个有选中键的 LOD 0 子网格占一个块。部分取消后可跳过序号，全部取消仍会生成零块 V4，安装时也要替换旧文件。

例如将女性 004 头部导出至以下暂存结构。两个文件名中的 `f_helm004_0000` 必须相同。

```text
staging/
  nativePC/pl/f_equip/pl004_0000/helm/mod/
    f_helm004_0000.mod3
    f_helm004_0000.mhwishape
```

## 用正式校验器核对

将 SDK 解压到游戏外，从 SDK 根目录打开 PowerShell，并在该目录下准备 `staging`。先扫描整个安装树，再查询目标块。两次调用后分别查看退出码。

```powershell
.\tools\check_equipment_shapes.exe .\staging\nativePC
$LASTEXITCODE
.\tools\check_equipment_shapes.exe .\staging\nativePC --mesh pl/f_equip/pl004_0000/helm/mod/f_helm004_0000.mod3 0
$LASTEXITCODE
```

全量输出应含预期模型、LOD0 序号、顶点数和勾选的键名。单目标查询应为 `loaded`，两次退出码均应为 0。空目录或没有配置的目标也可能返回 0，须同时核对输出。全取消时应确认零块文件确已生成且目标消失。发现不匹配时核对同次导出的 MOD3；发现独立 V3 时先确认文件归属，从原工程重新联合导出并手动移走旧 V3。运行时跳过独立 V3，校验器会报告路径并返回非零，健康 V4 仍会列出。

## 安装和重载

首次安装、替换 MOD3、增加或移除整个子网格目标时，完整退出游戏，将同次导出的已校验文件安装到游戏内对应的 `nativePC/pl/…` 目录，然后重新启动。

若只改动一个**已经加载**的子网格，且 MOD3 几何仍一致，先保留上一份 V4，在暂存目录重新导出、校验，再更新安装目录中的 V4。选中该目标，点击面板的 **重载当前子网格**。目录会重新读取，只更新请求块；同名键保留原权重，新键从零开始，兄弟目标仍沿用原预览。多个目标有改动时分别操作。成功后 API 客户端须重取该部位句柄并按名字选择键。读不到文件、块损坏、几何不符或超预算时，检查返回状态，保留上次成功的预览并修复后重试。[API 返回值](API.md)
