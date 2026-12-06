# MHWI BlendShape

为《怪物猎人：世界 冰原》的装备添加形态键（Blend Shape）。玩家可以在游戏内调节装备外形，其他 MOD 也可以通过 API 控制权重。支持本地主角的头、身、腕、腰、腿五个部位，形态键作用于 LOD 0 网格。

## 安装与试用

首个作者测试版支持 Steam Build 15539686、DirectX 12 和已核对的 Stracker’s Loader 4.0 标准加载链。其他加载器或第三方热重载机制的兼容性不作保证。以下路径均相对于游戏根目录。

1. 将 `MHWI-BlendShape.dll` 放入 `nativePC/plugins/`。要在游戏里用滑块调节，再将 `MHWI-BlendShape-Panel.dll` 放入同一目录。
2. 将装备的 `.mhwishape` 放入对应的模型目录。如果使用替换装备，将它与配套的 `.mod3` 放在一起。
3. 启动游戏，穿上对应装备。按 **Del** 打开面板，选中部位和子网格，拖动滑块查看形变。关闭面板后，当前权重会保留。[面板使用说明](panel/README.md)

**原版锁甲示例**　 将[女性锁甲胸甲示例](examples/f_body014_0000-lod0-0.mhwishape)放入 `nativePC/pl/f_equip/pl014_0000/body/mod/`。穿上对应胸甲后，在面板选择身体的子网格 0，把 `up` 从 0 拉到 1，胸甲会抬起。拉回 0 即可复原。

## 更新或卸载运行时

`MHWI-BlendShape.dll` 随游戏进程常驻，不支持在游戏运行期间卸载、替换或热重载。**更新、替换或卸载前，必须完整退出游戏，并在任务管理器中确认 `MonsterHunterWorld.exe` 进程已经结束。** 此后即可在 `nativePC/plugins/` 中替换或移除运行时 DLL。下次启动游戏时加载新安装的版本。

## 制作形态键

在 Blender 中为装备的 LOD 0 网格添加相对于 `Basis` 的命名形态键。使用 **文件 → 导出 → MHW MOD3**，选中目标集合，勾选 **同时导出装备形态键**。将导出的 MOD3 和配套的 `.mhwishape` 一起安装。修改已有形态键后，覆盖形态键文件，点击游戏面板中的 **重载当前子网格** 即可预览。[Blender 导出插件](https://github.com/Mi1ice/MHW-Model-Editor-BlendShape)

## 构建与接入

安装 Visual Studio x64 C++ 工具链和 Windows SDK，在 x64 开发者 PowerShell 中从仓库根目录运行以下命令。

```powershell
./runtime/build-equipment.ps1
```

运行时 DLL 输出到 `build/equipment/MHWI-BlendShape.dll`。[面板构建说明](panel/README.md#构建和回归) · [离线回归脚本](runtime/test/run-offline.ps1)

其他 MOD 可以枚举当前装备的形态键、读写权重，或一次提交多个键的权重。[公开 API](runtime/include/equipment_api.h) · [C++ 调用示例](examples/equipment_client.cpp)
