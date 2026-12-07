# MHWI BlendShape

为《怪物猎人：世界 冰原》的装备添加形态键（Blend Shape）。形变支持本地主角头、身、腕、腰、腿五个部位的 LOD 0 网格，限于已验证的主画面绘制路径。部分装备或材质可能保持原形，阴影仍沿用基础轮廓。

**AI 辅助声明**　本仓库由 Mi1ice 维护。OpenAI 的 AI 编程助手 Codex 参与了本仓库的开发和文档编写。

## 安装与使用

运行时包（`runtime`）：提供形态键能力，使用现成的装备形态键 MOD 需安装。

SDK包（`sdk`）：提供校验器、API 头文件及示例。供开发使用。

[Blender插件](https://github.com/Mi1ice/MHW-Model-Editor-BlendShape)：提供mod3与mhwishape联合导出功能。基于[MHW_Model_Editor](https://github.com/chikichikibangbang/MHW_Model_Editor)修改。

已验证的运行时所需环境：Steam Build 15539686，DirectX 12，安装 [Stracker’s Loader](https://www.nexusmods.com/monsterhunterworld/mods/1982?tab=files)
。其他加载器或第三方热重载机制的兼容性未经验证。以下路径均相对于游戏根目录。

1. 将 `MHWI-BlendShape.dll` 放入 `nativePC/plugins/`。
2. 将 `.mhwishape` 放入对应装备的模型目录，文件名须与目标 `.mod3` 同基名。例如，`f_helm004_0000.mod3` 对应 `f_helm004_0000.mhwishape`。

## 更新或卸载

`MHWI-BlendShape.dll` 随游戏进程常驻，不支持在游戏运行期间卸载、替换或热重载。**更新、替换或卸载前，必须完整退出游戏。** 此后即可在 `nativePC/plugins/` 中替换或移除运行时 DLL。重新启动游戏以加载新安装的版本。

## 其它的工具

API 测试面板（`api-test-panel`）：提供一个游戏内调节形态键的面板，供测试使用。

切换人物面部与头发显示（`FaceHairToggle`）：切换人物面部与头发显示，供测试使用。

## 制作形态键

在 Blender 中为装备的 LOD 0 网格添加相对于 `Basis` 的命名形态键。使用 **文件 → 导出 → MHW MOD3**，选中目标集合，勾选 **同时导出装备形态键**。将导出的 MOD3 和配套的 `.mhwishape` 一起安装。每份 V4 包含该模型本次选中的全部 LOD 0 子网格与键。修改已有形态键后，覆盖形态键文件，点击游戏面板中的 **重载当前子网格** 即可预览。[作者工具使用教程](docs/AUTHOR.md)

联合导出全部取消选择时会写出零块 V4，安装时也应一并替换。增加或移除整个子网格目标后，重新启动游戏以刷新目录。热重载失败会保留上次可用的预览和权重。历史锁甲示例及逐点参考保留在源码与离线夹具中。 [安装与热重载](docs/AUTHOR.md#安装和重载)

使用 `check_equipment_shapes.exe <暂存的 nativePC 根目录>` 检查实际模型、LOD 0 序号及键名，或追加 `--mesh <模型相对路径> <LOD 0 序号>` 查询单个目标。文件上限 64 MiB（含头和块目录），每块 32 MiB，每目标最多 1,024 个键、64 MiB 展开位移。 [校验器命令与输出示例](docs/AUTHOR.md#用正式校验器核对)

有关文件头、块目录和形态键编码，见 [V4 文件格式参考](docs/MHWISHAPE-V4.md)。

## 构建与接入

安装 Visual Studio x64 C++ 工具链和 Windows SDK，在 x64 开发者 PowerShell 中从仓库根目录运行以下命令。

```powershell
./runtime/build-equipment.ps1
```

运行时 DLL 输出到 `build/equipment/MHWI-BlendShape.dll`。[面板构建说明](panel/README.md#构建和回归) · [离线回归脚本](runtime/test/run-offline.ps1)

## 许可证

运行时代码、校验器、公开 API 头文件、SDK 示例、可选测试面板自有代码及作者指南采用 MIT 许可证。[许可范围](LICENSE.md) · [MIT 许可全文](LICENSES/MIT.txt)

游戏及其素材的权利归原权利人所有。第三方组件适用各自的许可证。[组件署名与第三方许可](docs/CREDITS.md)
