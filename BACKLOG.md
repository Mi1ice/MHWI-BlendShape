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
| P1 | Closed | **CIR · 共用角色选择。** 2026-12-14 有条件验收通过。选档预览与自动表情共用 Runtime 目标。同次在线转离线后无需重新绑定，手动权重可归零。[验收范围](facial_expression/README.md#共用角色选择验收) · [本地报告](../CharacterInstanceResearch/docs/report/CIR-009-results.md) | 初始离线、多人同屏和其余未验项保留，不阻塞结案。 |
| P1 | Open | **TR-02 · 多目标跨批绘制一致性。** 离线用例中，同组权重写入成功后，胸甲已形变，腕甲仍可能回退到基础几何。[GPU 反例](../MHWI-BlendShapeResearch/docs/report/old%20archive/TR-02-validation.md) · [范围决定](../MHWI-BlendShapeResearch/docs/task/old%20archive/TR-02.md) | 正常游戏中可重复看到部位不同步，且明显影响作品使用时，重新评估。 |
| P2 | Open | **TR-08 · 实际作品性能与容量。** 量化性能基线来自 V3。多套 V4 作品共用驻留预算。RR-005 修复空闲帧率回归后，用户确认空闲帧率恢复，单网格与持续形变性能通过。反复换装的轻微卡顿已接受，未采集帧时间。[实机观察](../MHWI-BlendShapeResearch/docs/report/RuntimeRefactoring/RR-005-acceptance.md#6-实机清单) · [V3 测量](../MHWI-BlendShapeResearch/docs/report/old%20archive/TR-08-kaguya.md) · [容量验收](../MHWI-BlendShapeResearch/docs/report/old%20archive/TR-03-05-closure.md) | 具体 V4 作品出现可复现的卡顿、持续内存增长或超预算拒绝时，按作品规模实测。 |
| P2 | Open | **Runtime 回调异常保护。** 复制回调记录上传信息时可能分配内存，该路径未见分配异常处理。仅有源码证据，未注入故障或观察到实机异常。[RS-001 §4.2](../MHWI-BlendShapeResearch/docs/report/RuntimeStandardize/RS-001.md#42-回调异常处理覆盖不完整12) | 独立评估异常传播和跟踪失败后旧上传证据失效的问题，不依赖 Runtime 重构排期。 |
| P2 | Closed | **分离静态形态键资源与动态实例状态。** RR-002 已将请求权重和请求标志移出 `Preview`，仅为当前穿戴的匹配网格分配。重新穿戴从零开始，同穿戴重载按键名保留权重。[RS-001 §4.1](../MHWI-BlendShapeResearch/docs/report/RuntimeStandardize/RS-001.md#41-静态资源持有动态请求89) · [RR-002 实施](../MHWI-BlendShapeResearch/docs/report/RuntimeRefactoring/RR-002-implementation.md) | 2026-12-15 随 RR-005 验收结案。静态资源仍全量预加载，按需加载另列。 |
| P2 | Closed | **收敛权重管理职责并解耦相关模块。** RR-003 与 RR-004 完成后， `EquipmentWeights` 统一管理请求、等待组和帧样本。C API 经协调入口读写，绘制端读取已发布样本并复核资源。公开 API 与 ABI 保持兼容。[RS-001 §3](../MHWI-BlendShapeResearch/docs/report/RuntimeStandardize/RS-001.md#3-功能已具备职责尚未充分分离) · [RR-005 审查](../MHWI-BlendShapeResearch/docs/review/RR-005-review.md) | 2026-12-15 随 RR-005 验收结案。复制回调异常保护继续独立跟踪。 |
| P2 | Deferred | **按需加载 + 有限容量缓存。** 运行时全量预加载形态键数据，未穿戴装备的数据也长期占用内存及驻留预算。后续拟按实际使用需求加载，并用有限容量的缓存复用已加载数据。预期可降低内存占用和启动加载成本，减少频繁换装时的重复加载，改善同时安装大量形态键 MOD 时的使用体验。 | 后续版本择机实施。届时明确加载时机、缓存容量、淘汰策略、换装行为、热重载及资源生命周期管理。 |
| P3 | Open | **TR-01 · 装备主画面兼容性。** 旧男性 001 有回退到原形的绘制。其共享索引缓冲区间的识别问题（IB-001）一并跟踪。另已支持标准颜色 VS、三个渲染目标、写深度的前向组合。[腰部 004 毛球](../MHWI-BlendShapeResearch/data/debug-waist-004-big-20261217/README.md)的 LOD 0 序号 9 在 WARP 和硬件离线测试中通过，2026-12-18 负责人反馈 `Big` 实测通过。[兼容性结案](../MHWI-BlendShapeResearch/docs/report/old%20archive/Compatibility-Milestone.md) · [IB-001 记录](../MHWI-BlendShapeResearch/data/task004/issues.json) | 收到具体装备、作品及可复现画面，或负责人决定扩大支持范围时，核查对应绘制。 |
| P3 | Deferred | **TR-06 · 阴影随形变更新。** 当前主画面装备可形变，投到受影面上的阴影仍沿用基础轮廓。[兼容性结案](../MHWI-BlendShapeResearch/docs/report/old%20archive/Compatibility-Milestone.md) | 需要支持动态阴影时，以同一姿态下调权和归零后的实际投影作为验收依据。 |
| P3 | Deferred | **多客户端仲裁** 具体规则：未被占用的形态键允许申请控制。更高优先级的客户端可以接管。相同优先级时，当前控制者优先，避免反复争抢。客户端结束控制时主动释放。已失去控制权的客户端不得继续写入或恢复旧权重。仲裁粒度为单个形态键，而不是整个子网格、装备部位或者 Runtime。 | 以后有需要调用api的再说。 |

## 面板的开发与跟踪事项

2026-12-16，负责人通过 [PR-006 简化实机验收](../MHWI-BlendShapeResearch/docs/report/PanelRefactoring/PR-006-acceptance.md)，[Panel Refactoring 全部六单](../MHWI-BlendShapeResearch/docs/task/PanelRefactoring/Panel.md)已关闭。P5 的显隐参数保持不变（发现 50 ms、续期 16 ms、有效期 100 ms）。后续装备配置已改为手动保存，自动表情总开关仍独立自动保存。

[Camare-006](../MHWI-BlendShapeResearch/docs/task/Camare/Camare-006.md) 已关闭。面板后台每轮最多读取 128 个键名，读完后再显示列表，给镜头快照续期留出时间。2026-12-17 负责人确认反复切换到头部时镜头不再异常回转。

| 优先级 | 状态 | 事项与现有证据 | 何时处理 |
| --- | --- | --- | --- |
| P1 | Closed | **面板直接绑定。** 勾选目标键即授权驱动。[CS-EXP-003](../MHWI-BlendShapeResearch/docs/task/FacialExpressionCutSence/Cutscene-003.md) | 已通过 ImGui 离线回归。 |
| P2 | Closed | **长列表滚到底部卡顿。** [原始现场记录](../MHWI-BlendShapeResearch/docs/report/PanelRefactoring/PR-006-acceptance.md#操作体验与已知现象)曾显示 10 FPS。Panel 已按实际显示范围和成员控制状态回读权重，避免遍历焦点与可见行之间的间隔。[排查与回归记录](../MHWI-BlendShapeResearch/data/debug-panel-1217/README.md) | 2026-12-17 负责人自行替换 DLL，实机确认帧率改善、功能无回归。未提供优化后具体帧率。 |
| P2 | Closed | **集会区域菜单预览脸部重叠。** [原始现象](../MHWI-BlendShapeResearch/docs/report/PanelRefactoring/PR-006-acceptance.md#集会区域菜单预览)发生在进入「移动至集会区域」时。Runtime 现按标题场景选择唯一有效预览角色，同一角色的菜单变化不再中断显隐。[PCI-004](../MHWI-BlendShapeResearch/docs/task/PreviewCharacterInstance/PCI-004.md) | 2026-12-18 负责人确认选档与集会菜单往返、快速切档及取消重进均无异常。原闪烁本次未复现。 |
| P2 | Open | **TR-09 · 面板呈现队列。** 更换呈现队列后，面板可能继续向旧队列提交。受测设置中尚无触发记录。[技术审查](../MHWI-BlendShapeResearch/docs/review/post-compatibility-technical-review.md) | 在支持的设置下切换显示配置并能复现面板故障时，记录设置并核对队列是否更换。 |
| P3 | Closed | **Panel 手动保存机制。** [Feat-001](../MHWI-BlendShapeResearch/docs/task/Feat-001.md) 的未保存修改仅在当前面板编辑会话内有效。每次保存成功后更新回滚基准，「放弃修改并关闭」仅撤销后续未保存的修改。 | 2026-12-17 负责人确认 FEAT-EXP-003 回滚修订版实机验收通过，工单已关闭。 |
| P3 | Deferred | **UX-03 · 面板独立发展。** 当前面板用于公开 API 测试。[面板说明](panel/README.md) | 功能扩展和界面改进待有具体使用需求时单独排期。影响现有测试功能的故障按实际影响跟踪。 |

## 自动表情开发与跟踪事项

[PR-006 性能观察](../MHWI-BlendShapeResearch/docs/report/PanelRefactoring/PR-006-acceptance.md#pr-exp-006d--性能对照)中，两版空闲均为 180–190 FPS。正常嘴部驱动时 P0 为 180–190 FPS，P5 为 170–180 FPS，均无明显卡顿。约 10 FPS 的区间差异仅作记录，尚不能确定固定开销或归因。

| 优先级 | 状态 | 事项与现有证据 | 何时处理 |
| --- | --- | --- | --- |
| P1 | Closed | **过场动画绑定。** 同一会话经标题进入受测画廊并重新读档后均能自动接管。[Cutscene-006 结项](../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/Cutscene-06.md) | 仅限[两部受测影片和当前装备](facial_expression/README.md#画廊过场验证范围)，未承诺全片连续驱动。 |
| P1 | Closed | **按绑定匹配当前穿戴。** 匹配后可自动重新接管，原值按穿戴隔离。[CS-EXP-003](../MHWI-BlendShapeResearch/docs/task/FacialExpressionCutSence/Cutscene-003.md) | 离线回归及[画廊与读档恢复实测](../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/Cutscene-02.md)通过。 |
| P3 | Deferred | **过场非阻塞保留事项。** `Incomplete`、`AppearanceChanged` 及任务过场兼容性。[Cutscene-005](../MHWI-BlendShapeResearch/docs/task/FacialExpressionCutSence/Cutscene-005.md) 缺合适存档，暂缓且未验收。 | 等待实际使用反馈。清晰面部出现表情中断、切回正脸未恢复或具体任务出现异常时再评估。 |
| P3 | Deferred | **目标网格有效蒙皮分类。** 研究保留实际解码条件、骨骼映射、职责和父链判定。同网格的骨骼表情与自动形态键表情须互斥。 [调查](../MHWI-BlendShapeResearch/docs/report/FacialExpression/FE-002.md) | 出现原生局部面部骨骼影响的装备目标及实际使用需求时，复核支持边界。 |
| P3 | Deferred | **直接网格面捕。** 直接测量人物面部网格的顶点变化来求解表情。可以说是一种游戏内的三维面捕，并重定向至表情形态键。更激进的做法是读取面部网格最终顶点与mod网格做全脸几何匹配，自动求解应该使用哪些形态键。 | 设想。 |
| P3 | Deferred | **多目标批量绘制等待。** | 优先关注实际使用表现。 |
| P3 | Deferred | **控制器异常停止后的残留权重** | 观察是否影响实际使用。 |
