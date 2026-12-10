# 总体架构

本项目为本地主角装备的形态键提供 D3D12 执行路径。Runtime 可独立构建和运行。Panel 是可选客户端；Facial Expression 随 Panel DLL 构建，由 Panel 的工作线程调用。

| 模块 | 接收什么 | 负责什么 |
| --- | --- | --- |
| Runtime（`MHWI-BlendShape.dll`） | 当前穿戴、形态键文件、装备 C API 请求和实际绘制 | 枚举 LOD 0 网格与键，保存基础权重，按请求观察当前网格并提供内容证据。分别保存基础帧样本和应用临时覆盖的绘制样本，在绘制录制与提交时复核资源和归属。 |
| Facial Expression（`facial_expression/`） | 原生脸姿态、用户绑定意图、当前装备目录及网格证据 | 计算几何特征和语义强度，按目标实际蒙皮的审计结果判断表情驱动资格，解析绑定并提交或释放覆盖。 |
| Panel（`MHWI-BlendShape-Panel.dll`） | 用户操作、装备 API 及表情会话状态 | 管理 UI、线程、事件和运行时连接。手动页读写基础权重；自动页设置开关和绑定，显示源信号及已接受的目标权重。 |

## 调用方向

Panel 的手动预览直接调用装备 C API。自动路径从 Panel 宿主进入 Facial Expression，再通过同一套装备客户端按名称解析 Runtime 导出。当前共享的客户端头文件位于 Panel 目录，表情计算可以独立于 ImGui 使用。Runtime 只依赖自身代码；其他 MOD 可以直接使用其通用接口。 [装备客户端](../../panel/EquipmentClient.hpp) · [Panel 宿主](../../panel/overlay.cpp) · [装备 C API](../API.md)

## 网格证据与业务资格

Runtime 证明某份内容来自当前穿戴和实际上传的网格，并据此校验覆盖请求。Facial Expression 用这份证据匹配已完成蒙皮审计的目标。同路径、同键名但带有效下颌蒙皮的目标，自动表情必须拒绝；独立客户端仍可对其申请通用覆盖。腕部普通键也可走同一接口。表情骨职责、标定、键名与模型白名单归 Facial Expression。 [表情架构](FacialExpression.md) · [目标资格实现](../../facial_expression/TargetEligibility.hpp)

## 权重与绘制

基础权重是面板或其他客户端通过通用权重接口保存的请求值。“手动调权”指用户在面板中的操作。Runtime 在帧边界生成基础帧样本，多网格组等待时保留上次可用的基础样本。临时覆盖在该样本的副本上替换指定键。撤销或到期后，已录制的过期覆盖在提交核验时回退，后续满足绘制条件的帧使用就绪的基础帧样本。调用被接受、基础权重读回成功和某一帧实际采用该值各有独立的验证点。 [覆盖状态与采样](../../runtime/src/weight_override.inc) · [绘制录制与提交](../../runtime/src/equipment_runtime.cpp)

涉及语义、映射或目标驱动模式的变更遵循[表情技术规范](../standards/FacialExpression.md)。当前可用范围与操作见[表情模块说明](../../facial_expression/README.md)和[面板说明](../../panel/README.md)。
