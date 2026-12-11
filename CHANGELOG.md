# MHWI BlendShape 变更记录

## Unreleased

- 自动表情页新增默认关闭的自动张嘴，支持已验证外观配置的女性原生脸。移除模型白名单，允许将眨眼和张嘴信号显式绑定至多个装备部位和 LOD 0 子网格。 [使用方法](panel/README.md#自动表情)
- 自动表情与手动调权共用 Runtime 批量权重接口。Facial Expression 在结束控制时恢复接管前的值。移除未发布的网格证据和临时权重覆盖接口，公开装备 ABI 保留原名称、签名及序号。 [接口契约](docs/API.md#批量权重与画面生效)
- 自动表情的采样、映射和目标绑定已迁入 `facial_expression/`，仍随 Panel DLL 构建。新增[总体架构](docs/architecture/Overview.md)与[自动表情架构](docs/architecture/FacialExpression.md)，并修订[表情技术规范](docs/standards/FacialExpression.md)。
- 面部表情技术规范 v0.3.4 确立稀疏几何优先的提取路线，以及正常原生动画过渡中的姿态采样要求。本项为文档修订。 [规范修订记录](docs/standards/FacialExpression.md#v034--2026-12-11)

## v0.1.0-alpha

- 测试面板更名为 **MHWI-BlendShape**，分为「装备形态键」和「自动表情」两个标签页。「自动表情」可分别读取本地女性角色的左、右眼睑闭合度，每侧可同时驱动多个装备部位和子网格的形态键。
- 左右眼睑的多选下拉框支持按键名实时搜索。中文可按片段匹配，英文字母忽略大小写，筛选时保留已选绑定。
- 隐藏面板后仍会跟随眼睑动作。换装或重载后会重新匹配绑定，停用时将仍可用的受控键归零。配置在本次游戏会话内有效。
