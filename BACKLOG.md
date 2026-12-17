# MHWI BlendShape 产品待办

## 目前待进行的事项

自动表情的原生数据层、几何特征层和首批三路语义信号已验收。中央分唇与表情映射已通过离线验收。[执行适配](../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/ExecutionAdapterLayer.md)已通过独立宿主离线审查。正式 Panel 已接入自动表情并保留手动预览，[实机验证工单](../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/Merge&Test.md)已验收关闭。FE-001、FE-002 与 Rearrange-001 保留旧实现的验收记录。 [当前表情架构](docs/architecture/FacialExpression.md)

## 开发与跟踪事项

P1 优先级最高，P3 最低。状态按以下口径填写：

- `Open`：问题仍在跟踪，达到表中触发条件时评估或处理。
- `Deferred`：已保留的开发方向，暂缓排期。
- `In Progress`：已开始处理。
- `Closed`：已有结论并结案，留存结案记录后可移出本表。

文中的研究证据为本地研究记录。相对路径 `../MHWI-BlendShapeResearch/` 和 `../CharacterInstanceResearch/` 指向与正式仓并排检出的研究仓，单独浏览本仓时可直接阅读表内的结论和触发条件。

| 优先级 | 状态 | 事项与现有证据 | 何时处理 |
| --- | --- | --- | --- |
| P1 | Open | **TR-02 · 多目标跨批绘制一致性。** 离线用例中，同组权重写入成功后，胸甲已形变，腕甲仍可能回退到基础几何。[GPU 反例](../MHWI-BlendShapeResearch/docs/report/old%20archive/TR-02-validation.md) · [范围决定](../MHWI-BlendShapeResearch/docs/task/old%20archive/TR-02.md) | 正常游戏中可重复看到部位不同步，且明显影响作品使用时，重新评估。 |
| P2 | Open | **TR-08 · 实际作品性能与容量。** 量化性能基线来自 V3。多套 V4 作品共用驻留预算。RR-005 修复空闲帧率回归后，用户确认空闲帧率恢复，单网格与持续形变性能通过。反复换装的轻微卡顿已接受，未采集帧时间。[实机观察](../MHWI-BlendShapeResearch/docs/report/RuntimeRefactoring/RR-005-acceptance.md#6-实机清单) · [V3 测量](../MHWI-BlendShapeResearch/docs/report/old%20archive/TR-08-kaguya.md) · [容量验收](../MHWI-BlendShapeResearch/docs/report/old%20archive/TR-03-05-closure.md) | 具体 V4 作品出现可复现的卡顿、持续内存增长或超预算拒绝时，按作品规模实测。 |
| P2 | Open | **Runtime 回调异常保护。** 复制回调记录上传信息时可能分配内存，该路径未见分配异常处理。仅有源码证据，未注入故障或观察到实机异常。[RS-001 §4.2](../MHWI-BlendShapeResearch/docs/report/RuntimeStandardize/RS-001.md#42-回调异常处理覆盖不完整12) | 独立评估异常传播和跟踪失败后旧上传证据失效的问题，不依赖 Runtime 重构排期。 |
| P2 | Deferred | **按需加载 + 有限容量缓存。** 运行时全量预加载形态键数据，未穿戴装备的数据也长期占用内存及驻留预算。后续拟按实际使用需求加载，并用有限容量的缓存复用已加载数据。预期可降低内存占用和启动加载成本，减少频繁换装时的重复加载，改善同时安装大量形态键 MOD 时的使用体验。 | 后续版本择机实施。届时明确加载时机、缓存容量、淘汰策略、换装行为、热重载及资源生命周期管理。 |
| P3 | Open | **TR-01 · 装备主画面兼容性。** 旧男性 001 有回退到原形的绘制。其共享索引缓冲区间的识别问题（IB-001）一并跟踪。另已支持标准颜色 VS、三个渲染目标、写深度的前向组合。[腰部 004 毛球](../MHWI-BlendShapeResearch/data/debug-waist-004-big-20261217/README.md)的 LOD 0 序号 9 在 WARP 和硬件离线测试中通过，2026-12-18 负责人反馈 `Big` 实测通过。[兼容性结案](../MHWI-BlendShapeResearch/docs/report/old%20archive/Compatibility-Milestone.md) · [IB-001 记录](../MHWI-BlendShapeResearch/data/task004/issues.json) | 收到具体装备、作品及可复现画面，或负责人决定扩大支持范围时，核查对应绘制。 |
| P3 | Deferred | **TR-06 · 阴影随形变更新。** 当前主画面装备可形变，投到受影面上的阴影仍沿用基础轮廓。[兼容性结案](../MHWI-BlendShapeResearch/docs/report/old%20archive/Compatibility-Milestone.md) | 需要支持动态阴影时，以同一姿态下调权和归零后的实际投影作为验收依据。 |
| P3 | Deferred | **多客户端仲裁** 具体规则：未被占用的形态键允许申请控制。更高优先级的客户端可以接管。相同优先级时，当前控制者优先，避免反复争抢。客户端结束控制时主动释放。已失去控制权的客户端不得继续写入或恢复旧权重。仲裁粒度为单个形态键，而不是整个子网格、装备部位或者 Runtime。 | 以后有需要调用api的再说。 |

## 面板的开发与跟踪事项

2026-12-16，负责人通过 [PR-006 简化实机验收](../MHWI-BlendShapeResearch/docs/report/PanelRefactoring/PR-006-acceptance.md)，[Panel Refactoring 全部六单](../MHWI-BlendShapeResearch/docs/task/PanelRefactoring/Panel.md)已关闭。P5 的显隐参数保持不变（发现 50 ms、续期 16 ms、有效期 100 ms）。后续装备配置已改为手动保存，自动表情总开关仍独立自动保存。

[Camare-006](../MHWI-BlendShapeResearch/docs/task/Camare/Camare-006.md) 已关闭。面板后台每轮最多读取 128 个键名，读完后再显示列表，给镜头快照续期留出时间。2026-12-17 负责人确认反复切换到头部时镜头不再异常回转。

| 优先级 | 状态 | 事项与现有证据 | 何时处理 |
| --- | --- | --- | --- |
| P2 | Open | **TR-09 · 面板呈现队列。** 更换呈现队列后，面板可能继续向旧队列提交。受测设置中尚无触发记录。[技术审查](../MHWI-BlendShapeResearch/docs/review/post-compatibility-technical-review.md) | 在支持的设置下切换显示配置并能复现面板故障时，记录设置并核对队列是否更换。 |
| P3 | Deferred | **UX-03 · 面板独立。** 当前面板用于公开 API 测试。[面板说明](panel/README.md) | 功能扩展和界面改进待有具体使用需求时单独排期。影响现有测试功能的故障按实际影响跟踪。 |

## 自动表情开发与跟踪事项

[PR-006 性能观察](../MHWI-BlendShapeResearch/docs/report/PanelRefactoring/PR-006-acceptance.md#pr-exp-006d--性能对照)中，两版空闲均为 180–190 FPS。正常嘴部驱动时 P0 为 180–190 FPS，P5 为 170–180 FPS，均无明显卡顿。约 10 FPS 的区间差异仅作记录，尚不能确定固定开销或归因。

| 优先级 | 状态 | 事项与现有证据 | 何时处理 |
| --- | --- | --- | --- |
| P3 | Deferred | **过场非阻塞保留事项。** `Incomplete`、`AppearanceChanged` 及任务过场兼容性。[Cutscene-005](../MHWI-BlendShapeResearch/docs/task/FacialExpressionCutSence/Cutscene-005.md) 缺合适存档，暂缓且未验收。 | 等待实际使用反馈。清晰面部出现表情中断、切回正脸未恢复或具体任务出现异常时再评估。 |
| P3 | Deferred | **目标网格有效蒙皮分类。** 研究保留实际解码条件、骨骼映射、职责和父链判定。同网格的骨骼表情与自动形态键表情须互斥。 [调查](../MHWI-BlendShapeResearch/docs/report/FacialExpression/FE-002.md) | 出现原生局部面部骨骼影响的装备目标及实际使用需求时，复核支持边界。 |
| P3 | Deferred | **直接网格面捕。** 直接测量人物面部网格的顶点变化来求解表情。可以说是一种游戏内的三维面捕，并重定向至表情形态键。更激进的做法是读取面部网格最终顶点与mod网格做全脸几何匹配，自动求解应该使用哪些形态键。 | 设想。 |
| P3 | Deferred | **多目标批量绘制等待。** | 优先关注实际使用表现。 |
| P3 | Deferred | **控制器异常停止后的残留权重** | 观察是否影响实际使用。 |
