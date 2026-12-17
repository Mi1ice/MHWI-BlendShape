# MHWI BlendShape

为《怪物猎人：世界 冰原》的装备添加形态键（Blend Shape）。形变面向当前目标角色头、身、腕、腰、腿五个部位的 LOD 0 网格，限于已验证的主画面绘制路径。部分装备或材质可能保持原形，阴影仍沿用基础轮廓。

默认驱动本地主角。标题场景中，Runtime 只驱动当前唯一开启 Draw 的有效预览角色。同一角色从选档进入集会区域菜单时，菜单变化本身不会重置形态键。每次仅驱动一个角色。使用自动表情时请配套更新 [Panel](panel/README.md)。

已在普通选档、集会区域菜单、画廊选档、基地及两部画廊影片中实测。同次游戏由在线转离线后，自动表情无需重新绑定，手动权重可能归零。启动即离线和多人同屏尚未实测。[角色选择验收范围](facial_expression/README.md#共用角色选择验收)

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

## 其它工具

[API 测试面板](panel/README.md)（`api-test-panel`）提供「装备形态键」「自动表情」「脸发显隐」三页。按 **Del** 打开面板，在普通游戏场景中可旋转、升降和缩放预览镜头。要保留装备修改，请点击「保存配置」或在关闭时选择「保存并关闭」。原生采集 Hook 创建失败时，面板支持自动和手动重试。

当前分支的[表情模块](facial_expression/README.md#执行适配层)可将下颌开合、中央分唇和左右眼闭合映射到装备形态键。正式 Panel 已在受测装备上通过[实机验收](facial_expression/README.md#正式-panel-实机验收)，覆盖多目标驱动、手动互斥、原权重恢复和表情过渡，并完成性能采样。

脸发显隐已并入 Panel，按装备模型保存，取消 Ctrl+H 和独立 DLL。升级前请退出游戏，将历史 `nativePC/plugins/FaceHairToggle.dll` 备份到加载目录外，再安装新版 Panel。[迁移与显隐说明](panel/README.md#脸发显隐与旧版迁移)

## 关于性能

**历史 V3 测试基线。** 下列结果来自 V3 装备样本。当前 V4 作品的性能尚待单独测量。

测试环境为AMD Ryzen 7 9800X3D 8-Core Processor、NVIDIA GeForce RTX 5070 Ti、32GB。游戏 Build 15539686、DX12、无边框 1920×1080、垂直同步关闭、帧率无上限，固定场景、镜头和姿态。测试用mod含 11 份 V3，共 45,851,062 字节。重点目标为头部 LOD 0/2（4,725 顶点、821 键）的 `vrc.v_aa` 及身体 LOD 0/0（18,626 顶点、146 键）的 `Chest2_____胸2_胸元`。

**在测试环境下，运行时对FPS的影响约在15FPS左右。** 具体测试结果如下：

| 稳定状态 | 有效帧数 | 平均 FPS | 中位数 ms | P95 ms | P99 ms | 工作集／私有内存 MiB¹ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| P0 整套未启用 | 6361／6355 | 212.06／211.90 | 4.684／4.689 | 5.034／5.013 | 5.231／5.235 | 2284.53／8517.92 |
| P1 启用，从未调权 | 5918／5936 | 197.27／197.92 | 5.044／5.025 | 5.377／5.359 | 5.577／5.581 | 2369.19／8812.13 |
| P2 两目标恒定 0.5 | 5845／5902 | 194.92／196.77 | 5.101／5.056 | 5.446／5.366 | 5.659／5.559 | 2366.68／8817.17 |
| P3 两目标连续调权 | 5846／5870 | 194.88／195.72 | 5.103／5.085 | 5.442／5.399 | 5.662／5.570 | 2366.66／8816.59 |
| P4 使用后归零 | 5815／5850 | 193.88／194.91 | 5.126／5.103 | 5.476／5.436 | 5.690／5.676 | 2366.71／8816.23 |
| P5 面板展开 821 键，空闲 | 5250／5275 | 175.02／175.91 | 5.673／5.650 | 6.059／6.023 | 6.394／6.261 | 2387.39／8836.64 |

## 制作形态键

在 Blender 的 **网格数据属性 → 形态键** 中设置勾选和锁定状态。打开 **文件 → 导出 → MHW Model Editor → MHW MOD3**，选择目标集合并勾选 **同时导出装备形态键**。先校验，再成对安装本次导出的 MOD3 和 V4 `.mhwishape`。[作者工具使用教程](docs/AUTHOR.md#设置形态键并联合导出)

整个模型没有独立通道时，联合导出仍会写出零块 V4，安装时用它替换旧文件。若 MOD3 几何未变，点击面板的 **重载形态键** 可更新所选子网格，或依次更新当前部位已加载形态键的全部子网格。替换 MOD3 或增减整个子网格目标时，须完整退出游戏后安装并重新启动。[安装与热重载](docs/AUTHOR.md#安装和重载)

如果滑块数值改变但装备外形不变，可临时开启[绘制诊断日志](docs/AUTHOR.md#绘制诊断日志)排查。日志默认关闭。

使用 `check_equipment_shapes.exe <暂存的 nativePC 根目录>` 检查实际模型、LOD 0 序号及键名，或追加 `--mesh <模型相对路径> <LOD 0 序号>` 查询单个目标。文件上限 64 MiB（含头和块目录），每块 32 MiB，每目标最多 1,024 个键、64 MiB 展开位移。 [校验器命令与输出示例](docs/AUTHOR.md#用正式校验器核对)

有关文件头、块目录和形态键编码，见 [V4 文件格式参考](docs/MHWISHAPE-V4.md)。历史锁甲示例及逐点参考保留在源码与离线夹具中。

## 构建与接入

开发文档 · [总体架构](docs/architecture/Overview.md) · [Runtime 技术规范](docs/standards/Runtime.md) · [自动表情架构](docs/architecture/FacialExpression.md) · [表情技术规范](docs/standards/FacialExpression.md) · [装备 API](docs/API.md) · [产品待办](BACKLOG.md)

安装 Visual Studio x64 C++ 工具链和 Windows SDK，在 x64 开发者 PowerShell 中从仓库根目录运行以下命令。

```powershell
./runtime/build-equipment.ps1
```

运行时 DLL 输出到 `build/equipment/MHWI-BlendShape.dll`。[面板构建说明](panel/README.md#构建和回归) · [离线回归脚本](runtime/test/run-offline.ps1)

## 许可证

运行时代码、校验器、公开 API 头文件、SDK 示例、可选测试面板自有代码及作者指南采用 MIT 许可证。[许可范围](LICENSE.md) · [MIT 许可全文](LICENSES/MIT.txt)

游戏及其素材的权利归原权利人所有。第三方组件适用各自的许可证。[组件署名与第三方许可](docs/CREDITS.md)
