# MHWI BlendShape 变更记录

## Unreleased

- 自动表情页新增默认关闭的自动张嘴，支持已验证外观配置的女性原生脸。左右眨眼和张嘴共用临时模型白名单，当前准入 Kaguya 头部 LOD 0 子网格 2。其他网格的自动眨眼绑定暂不可用，手动调权仍可使用。
- Runtime 新增 `MHWI_GetEquipmentMeshEvidence`（21）和 `MHWI_SetEquipmentWeightOverride`（22）。独立客户端也可对一个已取证网格请求临时覆盖；撤销或到期后，后续有效绘制采用手动帧样本。既有公开手动 ABI 保留。开发版旧入口 `MHWI_SetAutomaticEquipmentKeys` 已移除，自动功能请配套更新两份 DLL。 [接口契约](docs/API.md#网格证据与临时权重覆盖)
- 自动表情的采样、映射和目标准入已迁入 `facial_expression/`，仍随 Panel DLL 构建。新增[总体架构](docs/architecture/Overview.md)与[自动表情架构](docs/architecture/FacialExpression.md)，并修订[表情技术规范](docs/standards/FacialExpression.md)。

## v0.1.0-alpha

- 测试面板更名为 **MHWI-BlendShape**，分为「装备形态键」和「自动表情」两个标签页。「自动表情」可分别读取本地女性角色的左、右眼睑闭合度，每侧可同时驱动多个装备部位和子网格的形态键。
- 左右眼睑的多选下拉框支持按键名实时搜索。中文可按片段匹配，英文字母忽略大小写，筛选时保留已选绑定。
- 隐藏面板后仍会跟随眼睑动作。换装或重载后会重新匹配绑定，停用时将仍可用的受控键归零。配置在本次游戏会话内有效。
