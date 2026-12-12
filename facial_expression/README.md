# 自动表情模块

当前已实现并验收原生数据层和几何特征层。模块输出标准骨骼姿态及带有效状态的几何测量。语义强度、目标绑定和自动权重提交尚未接入，Panel 只提供装备形态键手动预览。 [架构](../docs/architecture/FacialExpression.md) · [技术规范](../docs/standards/FacialExpression.md)

## 原生数据层

| 文件 | 职责 |
| --- | --- |
| `native/FacePoseCapture.hpp` | 捕获同一次真实玩家面部更新中的局部姿态、外观与动画过渡数据，校验来源和样本时效。 |
| `native/FacePose.hpp` | 核验真脸身份、骨骼映射和层级，解码局部平移、旋转、比例及有效分量。 |
| `native/FaceAppearance.hpp` | 通过原生端点和已配对的过渡缓存还原统一参考外观下的动态姿态，输出分量有效位及父链覆盖。 |
| `native/Memory.hpp`、`native/Player.hpp`、`native/SupportedImage.hpp` | 提供受保护的内存读取、玩家选择及游戏映像校验。 |

实机输入以 `FacePoseCapture::Latest` 的返回值为准。仅当返回 `Ready` 或 `Partial` 且来源模型符合参考数据时，才将同次更新的 `update.standard` 交给几何层。调用方保留帧元数据。过期、重复序号和身份变化由输入端处理。

## 几何特征层

| 文件 | 职责 |
| --- | --- |
| [geometry/Reference.hpp](geometry/Reference.hpp) | 保存 `f_face000` 的固定参考骨链、点位依赖及蒙皮数据。 |
| [geometry/Geometry.hpp](geometry/Geometry.hpp) | `Evaluate` 按点位掩码计算所需骨链和稀疏蒙皮，返回头部绑定空间坐标 `headMm`。 |
| [geometry/Eyes.hpp](geometry/Eyes.hpp) | `EvaluateEyes` 按角色左、右眼请求，分别返回 `innerMm`、`centerMm`、`outerMm` 和等权 `meanMm`。 |
| [geometry/Mouth.hpp](geometry/Mouth.hpp) | `EvaluateMouth` 按项返回齿间距 `toothGapMm`、下颌开向角 `jawPitchDeg` 和中央唇隙 `centralLipGapMm`。 |

在调用方确认输入可用后，可以从同一份标准姿态取得双眼和口部测量。

```cpp
namespace g = facial_expression::geometry;
const auto eyes = g::EvaluateEyes(update.standard, {true, true});
const auto mouth = g::EvaluateMouth(update.standard, {true, true, true});
```

请求项默认关闭。逐项检查 `status`，只有 `g::Status::Valid` 时才读取 `value`。故障定位可查看 `failedFunction`。间距按上点 Y 减下点 Y 计算，保留零和负值，单位 mm。下颌角为 F372 相对 F373 的局部角度，单位为度。任一眼的三处睑隙全有效时才返回该眼均值，其他有效项仍可单独使用。

## 验证范围与复现

原生数据层由研究仓的 `MHWI-NativeFacePoseProbe.dll` 独立验证。历史实机验收覆盖 Steam Build 15539686、本地女性基础脸 `f_face000` 的受测外观、待机和原生动画过渡。 [原生数据层验收](../../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/NativeDataLayer.md)

在 VS x64 开发者 PowerShell 中，从并排的研究仓运行 `./tools/native-face-pose/build.ps1 -Dependencies $deps -Output $out`。脚本构建独立探针并运行已有的姿态与外观回归。第三方目录沿用面板构建中的 SafetyHook 依赖。 [验证脚本](../../MHWI-BlendShapeResearch/tools/native-face-pose/build.ps1) · [依赖目录](../panel/README.md#构建和回归)

几何层在 135 个有效 Action 的 58,378 个整数帧及 61,909 份实机归档姿态上完成完整网格对照。最终保留新内外侧眼睑点和原中央点。新点改善了近闭眼的跨动作排序，较大开口时左眼错序有所增加。眼球完全遮挡后睑隙仍会变化。离线计时未覆盖游戏内整条自动控制链。

在研究仓备好原版资源索引、归档、NumPy 和固定版动画工具后，运行 `./tools/FacialExpressionRe/GeometricFeatureLayer/validation/run.ps1`。脚本和数据保存在研究仓本地。 [几何特征层验收](../../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/GeometricFeatureLayer.md) · [验证结果与复现条件](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/GeometricFeatureLayer-04.md#6-复现)
