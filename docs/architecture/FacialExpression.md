# 自动表情架构

## 架构图

原生数据、几何特征、语义信号、表情映射和执行适配五层均已实现。原生采集由独立探针在游戏内验证。从标准姿态到 Runtime 请求的链路已在独立宿主通过离线验收，并用 WARP 核对实际资产的绘制。正式 Panel 已通过[实机验收](../../facial_expression/README.md#正式-panel-实机验收)，并完成受测场景的性能评估。[验证范围与复现](../../facial_expression/README.md#验证范围与复现)

下图展示数据流。虚线表示尚未接入的路径。

```mermaid
flowchart LR
    P["当前目标真实脸、辅助脸、外观"] --> N["原生数据层（Native Pose Provider）"]
    N -->|标准骨骼姿态| F["几何特征层（Feature Extractor）"]
    F -->|逐项有效的几何量| S["语义信号层（Semantic Signal Engine）"]
    U["可选上游记录（独立验身）"] -.-> S
    S -->|同一次求值的四路状态与强度| M["显式表情映射（Expression Profile）"]
    B["目标、规则与峰值"] --> M
    T["当前穿戴、选择句柄、键目录"] --> G["绑定匹配与权重接管"]
    B --> G
    M --> G
    G --> A["Execution Adapter"]
    A --> E["装备 C API · 请求权重"]
```

| 层级 | 输入 | 输出 |
|---|---|---|
| 原生数据层（Native Pose Provider） | Build、目标代号与角色地址、真实与辅助模型、映射、外观、读取前后身份 | 标准骨骼姿态、有效范围与帧元数据 |
| 几何特征层（Feature Extractor） | 当前标准姿态、测量请求与固定参考数据 | 左右睑隙、齿间距、下颌开向角、中央唇隙及逐项状态 |
| 语义信号层（Semantic Signal Engine） | 信号请求、同一标准姿态的几何测量及逐项状态 | `RequiredGeometry` 给出测量请求，`Evaluate` 返回 `jawOpen`、`lipOpen`、`blink.L`、`blink.R` 各自的状态与强度 |
| 表情映射层（Expression Profile） | 显式绑定与同一次求值的语义信号 | `RequiredSignals` 合并请求，`Evaluate` 逐键返回状态与有效权重 |
| 执行适配（Panel 或独立宿主） | 经授权的目标集合、当前穿戴与选择句柄、待写权重 | 整组请求结果与待释放记录 |

## 当前实现

### 原生数据与输入准入

工作线程从 Runtime 角色快照取得目标代号和角色地址，将值副本交给原生采集。采集回调不调用 Runtime。目标变化后旧帧及过渡缓存不得跨代发布或消费。旧版独立探针需要适配目标输入。

Panel 在原生面部更新的 CPU 矩阵入口采集局部姿态，用同次更新的外观端点、已配对过渡缓存和混合系数求得标准动态姿态。输出保留骨骼身份、父子关系、局部平移／旋转／比例、来源和时序、逐分量有效位及父链覆盖。 [采集实现](../../facial_expression/native/FacePoseCapture.hpp) · [标准化实现](../../facial_expression/native/FaceAppearance.hpp)

[执行会话](../../facial_expression/execution/Session.hpp)通过 `FacePoseCapture::Latest` 的返回值判断能否使用同次更新的 `standard`。只有 `Ready` 或 `Partial` 且序号更新时才可能求值。来源或外观变化时，先停止旧驱动并处理恢复。几何层只接收标准姿态和请求。

### 几何特征

[几何核心](../../facial_expression/geometry/Geometry.hpp)按请求合并所需点位及骨链，在一次求值内共享变换。使用女性参考骨架与固定蒙皮权重重建稀疏点位，消去头部运动后在头部绑定空间测量间距。核心无状态，同一标准姿态与请求得到相同结果。

[眼部](../../facial_expression/geometry/Eyes.hpp)按角色左右独立测量内、中、外三处睑隙及均值。[口部](../../facial_expression/geometry/Mouth.hpp)独立测量齿间距、中央唇隙和父骨局部下颌开向角。仅请求角度时无需蒙皮。故障按实际依赖传播，单侧眼或口部输入缺失不影响其余有效项。 [模块说明与验证入口](../../facial_expression/README.md)

### 语义信号

[Signals.hpp](../../facial_expression/semantic/Signals.hpp) 通过 `RequiredGeometry` 统一选择测量项。调用方保留来源及时序，并将同一标准姿态的测量交给 `Evaluate`。当前 `jawOpen` 需要齿间距和开向角，按角度调整充分开颌的齿距。计算无状态，唇隙与左右眼不影响下颌信号。`blink.L/R` 各自只请求同侧眼睑，分别归一化内、中、外三处间距后取平均。单侧缺测不影响另一侧和下颌。

新增的 `lipOpen` 只依赖同次中央唇隙，和下颌可分别请求。

### 表情映射

[Mapping.hpp](../../facial_expression/mapping/Mapping.hpp) 的 `Profile` 保存目标、规则与峰值。每次编辑后，调用方先用 `Profile::RequiredSignals()` 合并语义请求，再用 `semantic::RequiredGeometry` 确定测量项。空表不请求任何信号。求值时，同一份 `Signals` 可供多个目标复用。[调用示例](../../facial_expression/README.md#表情映射层)

例如，同时绑定独立下颌键与完整张嘴键时，缺少中央唇隙只会使完整张嘴键失效，独立下颌仍可输出。若分唇强度为有效零且下颌也有效，完整张嘴键输出 0。未绑定的键没有结果。

### 执行适配

Panel 将三种可选规则写入装备配置，独立保存全局开关。Worker 把本轮角色快照或失败交给 [Session](../../facial_expression/execution/Session.hpp)，再用同一份网格目录按模型路径、子网格序号及唯一键名定位手动值与绑定。启用后，已匹配、手动基线就绪且无需等待恢复的绑定共同决定信号和测量请求。无手动项时沿用共享请求。独立宿主仍可调用 `Update` 自行获取快照。多个目标共享同一次姿态求值。普通写入失败后等待下一份有效新姿态。`NoUpdate` 不重放普通请求，仍可提交恢复项。

会话按键保存接管前的请求值。首次写入获接受后接管，恢复写入获接受后释放。同一穿戴重载时按键名保留原值，确认换装或删键时作废旧记录。卸下时从当前列表移除，重穿从待写副本或装备文件恢复绑定，等待该穿戴的新姿态并重新读取实际请求。即使同轮重新授权也要先完成已触发的恢复。快照失败或槽暂时没有穿戴标识时暂停相关写入，保留未决原值。多网格绘制仍可能等待整组就绪。

[画廊过场](../../facial_expression/README.md#画廊过场验证范围)沿用上述流程，没有专用分支。返回标题时目标可以消失，保留选择并不保证持续接管。原生发布、执行层复核、Runtime 请求、帧采样和可见画面应分别判断。即使发布为 Ready，外观复核仍可能失败。

[Panel 工作线程](../../panel/overlay.cpp) 串行执行[命令与会话更新](../../panel/Expressions.hpp)、手动编辑和重载。绘制端在 GUI 锁内读取状态并排队操作，工作线程在写入前按当前穿戴复核控制权。首次需要姿态时在锁外安装采集。隐藏窗口仅停止界面刷新，面板故障停用时继续尝试恢复。[接管与恢复规则](../standards/FacialExpression.md#117-权重接管与恢复) · [帧采样](Overview.md#权重与绘制)

[原生采集器](../../facial_expression/native/FacePoseCapture.hpp) 在全部采集点通过签名、禁用态创建和覆盖长度检查后才发布实例并启用。准备失败会释放整批临时对象。只有创建失败允许 Panel 在同进程[自动或手动重试](../../panel/README.md)，每次重新校验。启用失败时重置 Hook，保留活动实例保护，阻止重复安装。
