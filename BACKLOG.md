# MHWI BlendShape 产品待办

## 目前待进行的事项

自动表情的原生数据层、几何特征层和首批三路语义信号已验收。中央分唇与表情映射已通过离线验收。[执行适配](../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/ExecutionAdapterLayer.md)已通过独立宿主离线审查。正式 Panel 已接入自动表情并保留手动预览，[实机验证工单](../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/Merge&Test.md)已验收关闭。FE-001、FE-002 与 Rearrange-001 保留旧实现的验收记录。 [当前表情架构](docs/architecture/FacialExpression.md)

## 开发与跟踪事项

P1 优先级最高，P3 最低。状态按以下口径填写：

- `Open`：问题仍在跟踪，达到表中触发条件时评估或处理。
- `Deferred`：已保留的开发方向，暂缓排期。
- `In Progress`：已开始处理。
- `Closed`：已有结论并结案，留存结案记录后可移出本表。

文中的研究证据为本地研究记录。相对路径 `../MHWI-BlendShapeResearch/` 指向与正式仓并排检出的研究仓，单独浏览本仓时可直接阅读表内的结论和触发条件。

| 优先级 | 状态 | 事项与现有证据 | 何时处理 |
| --- | --- | --- | --- |
| P1 | Open | **TR-02 · 多目标跨批绘制一致性。** 离线用例中，同组权重写入成功后，胸甲已形变，腕甲仍可能回退到基础几何。[GPU 反例](../MHWI-BlendShapeResearch/docs/report/old%20archive/TR-02-validation.md) · [范围决定](../MHWI-BlendShapeResearch/docs/task/old%20archive/TR-02.md) | 正常游戏中可重复看到部位不同步，且明显影响作品使用时，重新评估。 |
| P2 | Open | **TR-08 · 实际作品性能与容量。** 已验收的性能基线来自 V3。多套 V4 作品共用驻留预算。[V3 测量](../MHWI-BlendShapeResearch/docs/report/old%20archive/TR-08-kaguya.md) · [容量验收](../MHWI-BlendShapeResearch/docs/report/old%20archive/TR-03-05-closure.md) | 具体 V4 作品出现可复现的卡顿、持续内存增长或超预算拒绝时，按作品规模实测。 |
| P2 | Deferred | **按需加载 + 有限容量缓存。** 运行时全量预加载形态键数据，未穿戴装备的数据也长期占用内存及驻留预算。后续拟按实际使用需求加载，并用有限容量的缓存复用已加载数据。预期可降低内存占用和启动加载成本，减少频繁换装时的重复加载，改善同时安装大量形态键 MOD 时的使用体验。 | 后续版本择机实施。届时明确加载时机、缓存容量、淘汰策略、换装行为、热重载及资源生命周期管理。 |
| P3 | Open | **TR-01 · 装备主画面兼容性。** 旧男性 001 有回退到原形的绘制。其共享索引缓冲区间的识别问题（IB-001）一并跟踪。[兼容性结案](../MHWI-BlendShapeResearch/docs/report/old%20archive/Compatibility-Milestone.md) · [IB-001 记录](../MHWI-BlendShapeResearch/data/task004/issues.json) | 收到具体装备、作品及可复现画面，或负责人决定扩大支持范围时，核查对应绘制。 |
| P3 | Deferred | **TR-06 · 阴影随形变更新。** 当前主画面装备可形变，投到受影面上的阴影仍沿用基础轮廓。[兼容性结案](../MHWI-BlendShapeResearch/docs/report/old%20archive/Compatibility-Milestone.md) | 需要支持动态阴影时，以同一姿态下调权和归零后的实际投影作为验收依据。 |
| P3 | Deferred | **多客户端仲裁** 具体规则：未被占用的形态键允许申请控制。更高优先级的客户端可以接管。相同优先级时，当前控制者优先，避免反复争抢。客户端结束控制时主动释放。已失去控制权的客户端不得继续写入或恢复旧权重。仲裁粒度为单个形态键，而不是整个子网格、装备部位或者 Runtime。 | 以后有需要调用api的再说。 |

## 面板的开发与跟踪事项

| 优先级 | 状态 | 事项与现有证据 | 何时处理 |
| --- | --- | --- | --- |
| P1 | Closed | **眨眼、张嘴统一入口。** [自动表情页](panel/README.md#自动表情)支持左右眼、下颌、分唇和完整张嘴绑定。 | 2026-12-13 随 Merge&Test 验收关闭。 |
| P2 | Open | **TR-09 · 面板呈现队列。** 更换呈现队列后，面板可能继续向旧队列提交。受测设置中尚无触发记录。[技术审查](../MHWI-BlendShapeResearch/docs/review/post-compatibility-technical-review.md) | 在支持的设置下切换显示配置并能复现面板故障时，记录设置并核对队列是否更换。 |
| P3 | Deferred | **UX-03 · 面板独立发展。** 当前面板用于公开 API 测试。[面板说明](panel/README.md) | 功能扩展和界面改进待有具体使用需求时单独排期。影响现有测试功能的故障按实际影响跟踪。 |

## 自动表情开发与跟踪事项

| 优先级 | 状态 | 事项与现有证据 | 何时处理 |
| --- | --- | --- | --- |
| P1 | Closed | **[Merge&Test · 正式集成与实机验证](../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/Merge&Test.md)。** 多目标驱动、手动互斥、过渡观感及同穿戴失效恢复通过，性能评估完成。 | 2026-12-13 验收关闭。姿态发布间隔、在线转离线时的装备枚举、批写分配与极端表情限制已归档为[非阻塞观察项](../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/Merge&Test.md#十非阻塞观察项)。 |
| P1 | Closed | **原生数据层的解耦。** 原生姿态采集及外观标准化通过独立探针验证。旧表情链已移除。 [当前状态](facial_expression/README.md) · [清理报告](../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/NativeDataLayer-Cleanup.md) | 2026-12-12 审查通过。 |
| P1 | Closed | **几何特征层。** 共用稀疏几何、三项口部测量、独立左右眼睑隙及扩展验证均已验收。扫描 135 个有效 Action，回放 61,909 份标准姿态，保留新内外侧眼睑点。该阶段仅做离线成本评估。 [任务记录](../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/GeometricFeatureLayer.md) · [全动作验证与选点](../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/GeometricFeatureLayer-04.md) | 2026-12-12 验收关闭。 |
| P1 | Closed | **表情映射层。** 已实现显式多目标映射、`lipOpen` 及完整张嘴联合规则。保留事件槽一帧闭唇偏差。 [工单](../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/ExpressionMappingLayer.md) | 2026-12-12 审查通过，离线验收关闭。 |
| P1 | Closed | **执行适配层。** 独立宿主已验证按穿戴接管、批写和恢复。正式 Panel 的实机验收见 Merge&Test。 [审查记录](../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/ExecutionAdapterLayer-results.md#6-需求与正确性审查) | 2026-12-12 离线审查通过，R-01 至 R-03 暂缓处理。 |
| P1 | Closed | **语义信号层。** `jawOpen` 采用 `linearOnset`，`blink.L/R` 采用 C2。三路独立有效性、几何回归和扩展性评估通过审查。该阶段仅完成离线验证，保留 Action 107 右眼偏差及其他语义歧义。 [任务记录](../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/SemanticSignalLayer.md) · [统一验证与实机关注项](../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/SemanticSignalLayer-04.md) | 2026-12-12 离线验收关闭。 |
| — | Closed | **FE-002 · 执行机制简化与多网格控制恢复。** Kaguya 与 Lazuli 实机验收通过，覆盖跨部位批量、原权重恢复、重载和换装。 [实机验收](../MHWI-BlendShapeResearch/docs/report/FacialExpression/FE-002-multi-target.md#实机验收) | 2026-12-11 验收关闭。 |
| — | Deferred | **目标网格有效蒙皮分类。** 研究保留实际解码条件、骨骼映射、职责和父链判定。同网格的骨骼表情与自动形态键表情须互斥。 [调查](../MHWI-BlendShapeResearch/docs/report/FacialExpression/FE-002.md) | 出现原生局部面部骨骼影响的装备目标及实际使用需求时，复核支持边界。 |
| — | Closed | **Rearrange-001 · 模块迁移与 Runtime 通用性。** 表情职责迁入 `facial_expression/`（`1ea7b28`），Runtime 提供网格证据和临时覆盖（`27ec42a`）。独立客户端已在腕部普通键验证覆盖、撤销与到期恢复。 [最终验收](../MHWI-BlendShapeResearch/docs/task/Rearrange-001.md#最终验收与关闭记录) | 2026-12-10 验收关闭。 |
| P1 | Closed | **FE-001 · 最小张嘴实验。** 已验证女性原生脸驱动 Kaguya 张嘴形态键，并完成正式迁移和实机验收。 [关闭记录](../MHWI-BlendShapeResearch/docs/task/FacialExpression/FE-001.md#关闭记录) | 已完成。 |
| P1 | Closed | **基于解包资源与旧实现的前期调查。** 已梳理原生姿态、几何测量和表情映射的逻辑职责，并确定同网格驱动互斥原则。 [架构与决策](../MHWI-BlendShapeResearch/docs/report/Native-Facial-Animation/NFA-008-decision.md) | 已完成。 |
| P3 | Deferred | **直接网格面捕。** 直接测量人物面部网格的顶点变化来求解表情。可以说是一种游戏内的三维面捕，并重定向至表情形态键。更激进的做法是读取面部网格最终顶点与mod网格做全脸几何匹配，自动求解应该使用哪些形态键。 | 设想。 |
| P3 | Deferred | **多目标批量绘制等待。** | 优先关注实际使用表现。 |
| P3 | Closed | **控制器异常停止后的残留权重** | 接受当前限制。 |