# 自动表情模块

本模块随 `MHWI-BlendShape-Panel.dll` 构建。Panel 宿主负责工作线程、唤醒事件和 UI。Runtime 可以单独构建并提供手动形态键。

| 职责 | 代码 |
| --- | --- |
| 原生姿态读取 | `native/` 负责共用的映像检查、内存读取和本地主角选择。 `blink/Source.hpp` 验证真实脸与辅助脸，`mouth/Source.hpp` 验证真实脸、外观与动画层。 |
| 几何测量和语义信号 | 两个 `Pose.hpp` 分别计算左右闭合度，以及下颌强度、唇隙强度和组合后的单键张嘴权重。`Sampler.hpp` 采样启用的来源，`Expressions.hpp` 处理有效性。仅眼睑的同玩家阶段差异最多保持 40 ms，嘴部输入失效即移除该路覆盖。 |
| 表情映射与执行适配 | `Expressions.hpp` 按会话内的部位、模型、网格与键名解析当前目标。经 `TargetEligibility.hpp` 核对实际网格证据后，向 Runtime 提交整份临时覆盖。 |

当前采样支持 Build 15539686 的本地女性角色。眼睑要求已验证的真实脸与辅助脸配对，嘴部限已验证外观的 `f_face000` 及稳定的单活动动画层。两路开关和显式绑定都只在当前会话内生效。构建、选择绑定和观察手动行状态见[面板操作](../panel/README.md#自动表情)。新增来源、特征或映射时遵循[五层职责及失效规则](../docs/architecture/FacialExpression.md)。

临时白名单目前只收录已审计的 Kaguya 头部 LOD0 子网格 2。摘要可以确认内容是否与审计样本相同。FE-002 的通用分类还需要可解码的顶点权重与骨索引、骨骼映射和父链、实际 LOD 与物理记录覆盖，以及具体骨骼职责的证据。 [装备接口](../docs/API.md#网格证据与临时权重覆盖) · [表情技术规范](../docs/standards/FacialExpression.md)
