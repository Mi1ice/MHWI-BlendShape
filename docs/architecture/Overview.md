# 总体架构

本项目为本地主角装备的形态键提供 D3D12 执行路径。Runtime 可独立构建和运行。Panel 是可选客户端；Facial Expression 随 Panel DLL 构建，由 Panel 的工作线程调用。

| 模块 | 接收什么 | 负责什么 |
| --- | --- | --- |
| Runtime（`MHWI-BlendShape.dll`） | 当前穿戴、形态键文件、装备 C API 请求和实际绘制 | 枚举 LOD 0 网格与键，核验执行目标，保存统一的请求权重。在绘制录制与提交时复核资源和归属，并执行形变。 |
| Facial Expression（`facial_expression/`） | 原生脸姿态、用户绑定意图和当前装备目录 | 计算表情信号及映射权重，解析显式绑定，接管和恢复各目标键。 |
| Panel（`MHWI-BlendShape-Panel.dll`） | 用户操作、装备 API 及表情会话状态 | 管理 UI、线程、事件和运行时连接。手动页读写请求权重并锁定自动控制中的键。自动页管理绑定和开关，显示信号与控制状态。 |

## 调用方向

Panel 的手动预览直接调用装备 C API。自动路径从 Panel 宿主进入 Facial Expression，再通过同一套装备客户端按名称解析 Runtime 导出。当前共享的客户端头文件位于 Panel 目录，表情计算可以独立于 ImGui 使用。Runtime 只依赖自身代码；其他 MOD 可以直接使用其通用接口。 [装备客户端](../../panel/EquipmentClient.hpp) · [Panel 宿主](../../panel/overlay.cpp) · [装备 C API](../API.md)

## 显式绑定

Facial Expression 用选择句柄与键名解析跨网格、跨部位的显式绑定，通过 Runtime 的通用批量接口提交，并按穿戴身份记录接管前的权重。目标支持边界与未来的蒙皮分类见技术规范。 [表情架构](FacialExpression.md) · [表情技术规范](../standards/FacialExpression.md#116-目标网格的表情驱动模式)

## 权重与绘制

请求权重是所有客户端共用的值。Runtime 在帧边界采样。多网格组等待绘制前提时，保留同穿戴同版本的上一帧样本，无可用样本时使用零值。请求接受、权重读回和某一帧实际采用该值各有独立的验证点。 [批量采样](../../runtime/src/equipped_meshes.inc) · [绘制录制与提交](../../runtime/src/equipment_runtime.cpp)

涉及语义、映射或目标驱动模式的变更遵循[表情技术规范](../standards/FacialExpression.md)。当前可用范围与操作见[表情模块说明](../../facial_expression/README.md)和[面板说明](../../panel/README.md)。
