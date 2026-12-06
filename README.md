# MHWI BlendShape

为《怪物猎人：世界 冰原》的装备添加形态键（Blend Shape）。玩家可以在游戏内调节装备外形，其他 MOD 也可以通过 API 控制权重。支持本地主角的头、身、腕、腰、腿五个部位，形态键作用于 LOD 0 网格。

## 安装与试用

首个作者测试版支持 Steam Build 15539686、DirectX 12 和已核对的 Stracker’s Loader 4.0 标准加载链。其他加载器或第三方热重载机制的兼容性不作保证。以下路径均相对于游戏根目录。

1. 将 `MHWI-BlendShape.dll` 放入 `nativePC/plugins/`。要在游戏里用滑块调节，再将 `MHWI-BlendShape-Panel.dll` 放入同一目录。
2. 将装备的 `.mhwishape` 放入对应的模型目录。如果使用替换装备，将它与配套的 `.mod3` 放在一起。
3. 启动游戏，穿上对应装备。按 **Del** 打开面板，选中部位和子网格，拖动滑块查看形变。关闭面板后，当前权重会保留。[面板使用说明](panel/README.md)

## 更新或卸载运行时

`MHWI-BlendShape.dll` 随游戏进程常驻，不支持在游戏运行期间卸载、替换或热重载。**更新、替换或卸载前，必须完整退出游戏，并在任务管理器中确认 `MonsterHunterWorld.exe` 进程已经结束。** 此后即可在 `nativePC/plugins/` 中替换或移除运行时 DLL。下次启动游戏时加载新安装的版本。

## 制作形态键

在 Blender 中为装备的 LOD 0 网格添加相对于 `Basis` 的命名形态键。使用 **文件 → 导出 → MHW MOD3**，选中目标集合，勾选 **同时导出装备形态键**。将导出的 MOD3 和配套的 `.mhwishape` 一起安装。例如 `f_helm004_0000.mod3` 与 `f_helm004_0000.mhwishape`。每份 V4 包含该模型本次选中的全部 LOD 0 子网格与键。修改已有形态键后，覆盖形态键文件，点击游戏面板中的 **重载当前子网格** 即可预览。[Blender 导出插件](https://github.com/Mi1ice/MHW-Model-Editor-BlendShape)

联合导出全部取消选择时会写出零块 V4，安装时也应一并替换。增加或移除整个子网格目标后，重新启动游戏以刷新目录。热重载失败会保留上次可用的预览和权重。旧开发版的独立 V3 由作者从原 Blender 工程重新导出，再手动移除旧文件。历史锁甲示例及逐点参考保留在源码与离线夹具中。

使用 `check_equipment_shapes.exe <暂存的 nativePC 根目录>` 检查实际模型、LOD 0 序号及键名，或追加 `--mesh <模型相对路径> <LOD 0 序号>` 查询单个目标。受检目录含旧 V3 会列出路径并返回非零，其他健康 V4 仍会列出。文件上限 64 MiB（含头和块目录），每块 32 MiB，每目标最多 1,024 个键、64 MiB 展开位移。

### V4 文件结构

文件采用 UTF-8，作者工具写 LF 换行。首行是 `MHWI_EQUIPMENT_V4 <集合标识> <块数>`。集合标识为 32 个小写十六进制字符，用于保护重导出时的文件归属。接下来每个目录项占一行，写 `<LOD 0 序号> <块字节数>`，序号递增且允许跳号。正文块紧跟目录，长度包含块末换行。块数为零时只有首行。

每块首行依次写 `0 ordinal record streamOffset verticesBefore indexBase firstIndex vertices indices vbBytes ibBytes stride positionSHA256 topologySHA256 keyCount`。同基名确定模型候选，每块仍须与该模型对应的实际几何配对。随后按顺序写键，`"键名" all x y z` 表示统一位移，`"键名" indexed` 后逐行写 `顶点序号 x y z`，省略的顶点位移为零。每个键以单独一行 `end` 结束。

## 构建与接入

安装 Visual Studio x64 C++ 工具链和 Windows SDK，在 x64 开发者 PowerShell 中从仓库根目录运行以下命令。

```powershell
./runtime/build-equipment.ps1
```

运行时 DLL 输出到 `build/equipment/MHWI-BlendShape.dll`。[面板构建说明](panel/README.md#构建和回归) · [离线回归脚本](runtime/test/run-offline.ps1)

### 批量权重与画面生效

其他 MOD 可以枚举当前装备的形态键，独立调节单个子网格的多个键，连续改变权重或归零。调用 `MHWI_SetEquipmentKeys` 可以一次写入多个目标。运行时整组接受或拒绝这次请求。返回 `MHWI_GROUP_ACCEPTED` 后，可以立即用 `MHWI_GetEquipmentKeyWeight` 读到请求值。运行时在帧边界统一采样权重，实际画面还取决于每个目标提交绘制时的条件。[公开 API](runtime/include/equipment_api.h) · [C++ 调用示例](examples/equipment_client.cpp)

**首个作者测试版支持已验证的正常拆批绘制，但不保证异常情况下所有目标在同一可见帧生效。** 例如，联动调节胸甲和腕甲时，胸甲可能已经按新权重绘制，后提交的腕甲若缺少深度与颜色配对，或录制后的顶点缓冲被重新上传，就可能在这一帧绘出基础几何。

在上述两种离线用例中，条件恢复后的首个完整帧，两件装备都按请求权重绘制，无需重新写入。其他故障的恢复行为，以及游戏中的发生频率、可见差异持续时间和实际作者影响，仍待确认。
