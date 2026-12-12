# 自动表情架构

## 架构图

当前已验收原生数据层、几何特征层和语义信号层。新增的中央分唇信号及显式映射已完成离线回归。验证范围见[模块说明](../../facial_expression/README.md#验证范围与复现)。图中实线表示当前数据流，虚线表示尚未接入的自动控制路径。

```mermaid
flowchart LR
    P["本地玩家真实脸、辅助脸、外观"] --> N["原生数据层（Native Pose Provider）"]
    N -->|标准骨骼姿态| F["几何特征层（Feature Extractor）"]
    F -->|逐项有效的几何量| S["语义信号层（Semantic Signal Engine）"]
    U["可选上游记录（独立验身）"] -.-> S
    S --> M["显式表情映射（Expression Profile）"]
    T["目标模型身份、有效蒙皮、键目录"] -.-> G["驱动资格与绑定所有权"]
    M -.-> G
    G -.-> A["Execution Adapter"]
    A -.-> E["装备 C API 与实际绘制"]
```

| 层级 | 输入 | 输出 |
|---|---|---|
| 原生数据层（Native Pose Provider） | Build、当前本地玩家、真实与辅助模型、映射、外观、读取前后身份 | 标准骨骼姿态、有效范围与帧元数据 |
| 几何特征层（Feature Extractor） | 当前标准姿态、测量请求与固定参考数据 | 左右睑隙、齿间距、下颌开向角、中央唇隙及逐项状态 |
| 语义信号层（Semantic Signal Engine） | 信号请求、同一标准姿态的几何测量及逐项状态 | `RequiredGeometry` 给出测量请求，`Evaluate` 返回 `jawOpen`、`lipOpen`、`blink.L`、`blink.R` 各自的状态与强度 |
| Expression Profile | 同一次求值的语义信号与显式绑定 | 逐键状态及有效目标权重 |
| Execution Adapter | 经授权的目标集合、当前穿戴与选择句柄、待写权重 | 整组请求结果与待释放记录 |

## 当前实现

### 原生数据与输入准入

独立研究探针在原生面部更新的 CPU 矩阵入口采集局部姿态，用同次更新的外观端点、已配对过渡缓存和混合系数求得标准动态姿态。输出保留骨骼身份、父子关系、局部平移／旋转／比例、来源和时序、逐分量有效位及父链覆盖。 [采集实现](../../facial_expression/native/FacePoseCapture.hpp) · [标准化实现](../../facial_expression/native/FaceAppearance.hpp)

实机调用方依据 `FacePoseCapture::Latest` 的返回值决定是否传入同次更新的 `standard`。来源、外观、时效和序号在此处核验。调用方保留对应帧的身份与时序信息，几何层只接收标准姿态和请求。

### 几何特征

[几何核心](../../facial_expression/geometry/Geometry.hpp)按请求合并所需点位及骨链，在一次求值内共享变换。使用女性参考骨架与固定蒙皮权重重建稀疏点位，消去头部运动后在头部绑定空间测量间距。核心无状态，同一标准姿态与请求得到相同结果。

[眼部](../../facial_expression/geometry/Eyes.hpp)按角色左右独立测量内、中、外三处睑隙及均值。[口部](../../facial_expression/geometry/Mouth.hpp)独立测量齿间距、中央唇隙和父骨局部下颌开向角。仅请求角度时无需蒙皮。故障按实际依赖传播，单侧眼或口部输入缺失不影响其余有效项。 [模块说明与验证入口](../../facial_expression/README.md)

### 语义信号

[Signals.hpp](../../facial_expression/semantic/Signals.hpp) 通过 `RequiredGeometry` 统一选择测量项。调用方保留来源及时序，并将同一标准姿态的测量交给 `Evaluate`。当前 `jawOpen` 需要齿间距和开向角，按角度调整充分开颌的齿距。计算无状态，唇隙与左右眼不影响下颌信号。`blink.L/R` 各自只请求同侧眼睑，分别归一化内、中、外三处间距后取平均。单侧缺测不影响另一侧和下颌。

新增的 `lipOpen` 只依赖同次中央唇隙，和下颌可分别请求。

### 表情映射

[Mapping.hpp](../../facial_expression/mapping/Mapping.hpp) 的 `Profile` 按绑定合并语义请求。调用方以同一帧的 `Signals` 逐项求值。左右眼、下颌和分唇可直接映射。完整张嘴键同时需要下颌与分唇，两项有效才取较小值。绑定只持有目标描述和规则。未绑定不输出，已绑定且失效返回状态，有效零返回权重 0。

## 后续层级

当前没有自动执行路径。目录核对、驱动资格、接管与恢复留待执行适配。Panel 仍直接调用装备 C API 提供手动读写与重载。 [总体架构](Overview.md) · [表情技术规范](../standards/FacialExpression.md)
