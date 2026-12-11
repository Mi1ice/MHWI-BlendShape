# 自动表情模块

`codex/native-face-pose` 当前实现原生数据层，由研究仓的 `MHWI-NativeFacePoseProbe.dll` 独立构建和验证。Panel 只提供装备形态键手动预览。 [架构](../docs/architecture/FacialExpression.md)

## 原生数据层

| 文件 | 职责 |
| --- | --- |
| `native/FacePoseCapture.hpp` | 捕获同一次真实玩家面部更新中的局部姿态、外观与动画过渡数据，校验来源和样本时效。 |
| `native/FacePose.hpp` | 核验真脸身份、骨骼映射和层级，解码局部平移、旋转、比例及有效分量。 |
| `native/FaceAppearance.hpp` | 通过原生端点和已配对的过渡缓存还原统一参考外观下的动态姿态，输出分量有效位及父链覆盖。 |

## 其它

| `native/Memory.hpp`、`native/Player.hpp`、`native/SupportedImage.hpp` | 提供受保护的内存读取、玩家选择及游戏映像校验。 |

历史实机验收覆盖 Steam Build 15539686、本地女性基础脸 `f_face000` 的受测外观、待机和原生动画过渡。几何特征及下游控制尚待开发。 [原生数据层验收](../../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/NativeDataLayer.md) · [技术规范](../docs/standards/FacialExpression.md)

在 VS x64 开发者 PowerShell 中，从并排的研究仓运行 `./tools/native-face-pose/build.ps1 -Dependencies $deps -Output $out`。脚本构建独立探针并运行已有的姿态与外观回归。第三方目录沿用面板构建中的 SafetyHook 依赖。 [验证脚本](../../MHWI-BlendShapeResearch/tools/native-face-pose/build.ps1) · [依赖目录](../panel/README.md#构建和回归)
