# 总体架构

本项目为当前目标角色装备的形态键提供 D3D12 执行路径。Runtime 可独立构建和运行。可选 Panel 提供手动预览、自动表情与脸发显隐。自动表情已接入五层实现并通过[受测场景的实机验收](../../facial_expression/README.md#正式-panel-实机验收)。

| 模块 | 接收什么 | 负责什么 |
| --- | --- | --- |
| Runtime（`MHWI-BlendShape.dll`） | 当前穿戴、形态键文件、装备 C API 请求和实际绘制 | 枚举 LOD 0 网格与键，核验执行目标，保存统一的请求权重。在绘制录制与提交时复核资源和归属，并执行形变。 |
| 原生数据层（`facial_expression/native/`） | 目标真脸的原生骨骼、外观上下文与过渡缓存 | 核验同次更新的局部姿态并输出统一参考外观下的标准姿态及有效范围。 |
| 几何特征层（`facial_expression/geometry/`） | 已准入的标准姿态与测量请求 | 在统一参考骨架上按需计算左右睑隙、齿间距、下颌开向角和中央唇隙，逐项报告有效性。 |
| 语义信号层（`facial_expression/semantic/`） | 信号请求和同一姿态的几何测量 | 给出所需测量，计算 `jawOpen`、`lipOpen`、`blink.L/R` 强度并逐路返回状态。 |
| 表情映射层（`facial_expression/mapping/`） | 显式绑定及同一次求值的语义信号 | 合并语义请求，逐键返回状态与目标权重。 |
| 执行适配层（`facial_expression/execution/`） | 用户绑定、当前穿戴、选择句柄、键目录与原生采集入口 | 解析当前目标，按穿戴和键保存原权重，通过通用接口批写和恢复。 |
| Panel（`MHWI-BlendShape-Panel.dll`） | 用户操作与装备 C API | 管理预览镜头、模型配置、手动权重读写、预览重载、原生采集与自动会话，执行手动互斥和基础脸发显隐。 |

## 角色选择

Runtime 在一次刷新内选择一个目标并复核五槽。区域栈顶为 `aTitle` 时使用唯一有效 Draw，其他情况沿用原生 MasterPlayer 首命中。标题预览按区域、栈深、栈顶及角色登记判断连续性，菜单状态不参与选择或换代。预览歧义或刷新复核失败时撤销目标。[选择实现](../../runtime/src/character_selection.h) · [快照契约](../API.md)

## 调用方向

Panel 的手动预览经装备客户端调用 Runtime 的 C API，其他 MOD 也可直接使用该接口。 [装备客户端](../../panel/EquipmentClient.hpp) · [装备 C API](../API.md)

表情模块从显式绑定确定所需信号与测量项，再用同一份标准姿态逐键求值。独立研究探针验证了原生采集。几何、语义和映射通过离线动画与实机归档回放验证。前四层均不依赖 Panel 或装备 Runtime。只有宿主调用执行适配层时才会向装备接口提交自动权重。 [自动表情架构](FacialExpression.md)

## 权重与绘制

Panel 依据 Runtime 的同轮角色快照合并五槽显隐请求。[显隐授权](../../panel/FaceHair.hpp)只供基础脸、头发和眼部反光的[绘制入口](../../panel/FaceHairHooks.hpp)使用。现场核验归属与有效期，失败即原调。装备形变和角色选择仍由 Runtime 负责。[显隐实测范围](../../panel/README.md#脸发显隐与旧版迁移)

请求权重是所有客户端共用的值。Runtime 在帧边界采样。多网格组等待绘制前提时，保留同穿戴同版本的上一帧样本，无可用样本时使用零值。请求接受、权重读回和某一帧实际采用该值各有独立的验证点。 [批量采样](../../runtime/src/equipment_weights.inc) · [绘制录制与提交](../../runtime/src/equipment_runtime.cpp)

Runtime 按[管线特征](../../runtime/src/equipment_draw_pipeline.h)区分深度与颜色配对绘制、独立前向绘制。标准颜色顶点着色器用于前向绘制时，须有三个渲染目标，启用 D32_FLOAT 深度测试、写入深度且比较函数为 `GREATER_EQUAL`。管线和当前绑定的根签名都须确认模型参数位于槽 21。几何匹配、归属与唯一性检查仍然适用。[绘制诊断日志](../AUTHOR.md#绘制诊断日志)只记录部分跳过原因，不改变绘制判定。

涉及语义、映射或目标驱动模式的变更遵循[表情技术规范](../standards/FacialExpression.md)。当前可用范围与操作见[表情模块说明](../../facial_expression/README.md)和[面板说明](../../panel/README.md)。
