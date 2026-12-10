# MHWI BlendShape 产品待办

## 目前待进行的事项

**暂无。** 等待更多测试结果。

## 开发与跟踪事项

P1 优先级最高，P3 最低。状态按以下口径填写：

- `Open`：问题仍在跟踪，达到表中触发条件时评估或处理。
- `Deferred`：已保留的开发方向，暂缓排期。
- `In Progress`：已开始处理。
- `Closed`：已有结论并结案，留存结案记录后可移出本表。

| 优先级 | 状态 | 事项与现有证据 | 何时处理 |
| --- | --- | --- | --- |
| P1 | Open | **TR-02 · 多目标跨批绘制一致性。** 离线用例中，同组权重写入成功后，胸甲已形变，腕甲仍可能回退到基础几何。[GPU 反例](../MHWI-BlendShapeResearch/docs/report/TR-02-validation.md) · [范围决定](../MHWI-BlendShapeResearch/docs/task/TR-02.md) | 正常游戏中可重复看到部位不同步，且明显影响作品使用时，重新评估。 |
| P2 | Open | **TR-08 · 实际作品性能与容量。** 已验收的性能基线来自 V3。多套 V4 作品共用驻留预算。[V3 测量](../MHWI-BlendShapeResearch/docs/report/TR-08-kaguya.md) · [容量验收](../MHWI-BlendShapeResearch/docs/report/TR-03-05-closure.md) | 具体 V4 作品出现可复现的卡顿、持续内存增长或超预算拒绝时，按作品规模实测。 |
| P2 | Deferred | **按需加载 + 有限容量缓存。** 运行时全量预加载形态键数据，未穿戴装备的数据也长期占用内存及驻留预算。后续拟按实际使用需求加载，并用有限容量的缓存复用已加载数据。预期可降低内存占用和启动加载成本，减少频繁换装时的重复加载，改善同时安装大量形态键 MOD 时的使用体验。 | 后续版本择机实施。届时明确加载时机、缓存容量、淘汰策略、换装行为、热重载及资源生命周期管理。 |
| P2 | Open | **TR-09 · 面板呈现队列。** 更换呈现队列后，面板可能继续向旧队列提交。受测设置中尚无触发记录。[技术审查](../MHWI-BlendShapeResearch/docs/review/post-compatibility-technical-review.md) | 在支持的设置下切换显示配置并能复现面板故障时，记录设置并核对队列是否更换。 |
| P3 | Open | **TR-01 · 装备主画面兼容性。** 旧男性 001 有回退到原形的绘制。其共享索引缓冲区间的识别问题（IB-001）一并跟踪。[兼容性结案](../MHWI-BlendShapeResearch/docs/report/Compatibility-Milestone.md) · [IB-001 记录](../MHWI-BlendShapeResearch/data/task004/issues.json) | 收到具体装备、作品及可复现画面，或负责人决定扩大支持范围时，核查对应绘制。 |
| P3 | Deferred | **TR-06 · 阴影随形变更新。** 当前主画面装备可形变，投到受影面上的阴影仍沿用基础轮廓。[兼容性结案](../MHWI-BlendShapeResearch/docs/report/Compatibility-Milestone.md) | 需要支持动态阴影时，以同一姿态下调权和归零后的实际投影作为验收依据。 |
| P3 | Deferred | **UX-03 · 面板独立发展。** 当前面板用于公开 API 测试。[面板说明](panel/README.md) | 功能扩展和界面改进待有具体使用需求时单独排期。影响现有测试功能的故障按实际影响跟踪。 |

## 面板的开发与跟踪事项

暂时放在这里。考虑独立成为一个项目。

| 优先级 | 状态 | 事项与现有证据 | 何时处理 |
| --- | --- | --- | --- |
| P1 | Close | **最小的张嘴实验（FE-001）。** 已验证女性原生脸驱动 Kaguya 张嘴形态键，并完成正式迁移和实机验收。 | 已完成。 |
| P1 | Close | **基于解包资源与旧实现的前期调查。** 文档置于本地仓库MHWI-BlendShapeResearch。 | 已完成。 |
| P3 | Deferred | **直接网格面捕。** 直接测量人物面部网格的顶点变化来求解表情。可以说是一种游戏内的三维面捕，并重定向至表情形态键。更激进的做法是读取面部网格最终顶点与mod网格做全脸几何匹配，自动求解应该使用哪些形态键。 | 设想。 |