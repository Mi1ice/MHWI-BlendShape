# 自动表情架构

## 当前实现

`codex/native-face-pose` 实现原生数据层。独立研究探针在原生面部更新的 CPU 矩阵入口采集局部姿态，用同次更新的外观端点、已配对过渡缓存和混合系数求得标准动态姿态。输出保留骨骼身份、父子关系、局部平移／旋转／比例、来源和时序、逐分量有效位及父链覆盖。 [采集实现](../../facial_expression/native/FacePoseCapture.hpp) · [标准化实现](../../facial_expression/native/FaceAppearance.hpp)

姿态来源和新鲜度由原生数据层校验。外观或身份变化、缺失的原生阶段、无法配对的缓存及异常分量由采集状态或有效位表示。已验证范围见原生数据层任务和实机记录。 [模块说明与验证入口](../../facial_expression/README.md)

Panel 直接调用装备 C API，提供手动读写与重载。研究探针单独使用原生数据层，Panel DLL 构建不包含该模块。 [总体架构](Overview.md)

## 后续层级

几何特征、语义信号、表情映射和执行适配属于后续开发。各层职责与限制见正式技术规范。旧实现从原分支的历史提交按需要迁移。 [表情技术规范](../standards/FacialExpression.md)
