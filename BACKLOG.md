# MHWI BlendShape 统一待办

本文记录首个作者测试版的发布判断。P1 优先处理，P2 按里程碑安排，P3 按实际需求排期。影响栏描述触发后果，阻塞栏说明发版前必须取得的结果。Closed 采用负责人正式结论，Open 和 Deferred 均保留未决事实。[版本目标与基线](ROADMAP.md)

## 技术问题

| 编号或名称 | 状态 | 影响及触发条件 | 证据 | 建议优先级 | 阻塞首版 | 后续方向 |
| --- | --- | --- | --- | --- | --- | --- |
| TR-04 · Hook 就绪 | Closed | 首个必要 Hook 安装失败会在本进程内关闭后续形变启用、权重写入和预览重载。恢复需完整退出并重启游戏。 | [正式结案与验收基线](../MHWI-BlendShapeResearch/docs/report/TR-04-closure.md)、[原审查][r1]、[Review-002 §3、7][r2] | 已结案（原 P1） | 否 | 有限实机覆盖带 RenderDoc 的冷启动及女性 004 胸甲。无 RenderDoc 的普通启动留待作者使用或发布回归自然覆盖。 |
| TR-07 · DLL 生命周期 | Closed | 已核对的 Stracker’s Loader 4.0 标准加载链保留插件引用，主 DLL 随进程常驻。负责人已验收完整退出后更新或卸载的策略。 | [正式验收](../MHWI-BlendShapeResearch/docs/task/TR-07.md)、[加载器与退出更新证据](../MHWI-BlendShapeResearch/docs/report/TR-07.md)、[Review-002 §3][r2] | 已结案（原 P1） | 否 | 首版仅支持该标准链。运行期间不支持卸载、替换或热重载 DLL。[作者更新说明](README.md#更新或卸载运行时) |
| TR-02 · 多目标同帧 | Open | 离线 GPU 反例中，非零预设切换后，胸甲深度和颜色均用新组，腕甲因顶点缓冲重传，两笔均回到基础几何。缺配对时腕甲深度也回到原形，颜色未绘制。游戏中的发生频率、可见持续时间和实际作者影响未知。 | [有限验证与 GPU 反例](../MHWI-BlendShapeResearch/docs/report/TR-02-validation.md)、[负责人验收与范围决定](../MHWI-BlendShapeResearch/docs/task/TR-02.md)、[原目标][r1]、[API][api] | P1 | 否。方案 B 已解除首版阻塞。若正常使用中出现可重复且明显妨碍作者使用的异常，重新评估。 | 严格跨批同帧一致性保留为长期目标。完整研究及修复暂缓，按实际使用需求另行授权。 |
| 男性组首次半权重异常 | Open，原因未定；有限复现已验收 | 帧 111808 中胸 9、10 的绘制均偏离 0.5。负责人初报六项均为 0.5，采后两项复读为 0、0.400622。补帧 151587 通过。缺少首帧写入与采样的同步记录。 | [006B][six]、[Review-002 §5][r2]、[有限复现](../MHWI-BlendShapeResearch/docs/report/M1-male-half-weight.md)、[正式验收](../MHWI-BlendShapeResearch/docs/task/M1-closure.md) | P1 | 否。本轮未触发已提交权重可重复丢失的阻塞条件。 | 专项已结束。保留首次失败帧、正式补帧及取证缺口。 |
| TR-01 · 有限主画面兼容 | Open，计划内增量已验收 | 旧男性 001 颜色 VS 仍被拒绝。未知材质或布局即使通过几何校验，也可能保持原形。 | [兼容性结案][compat]、[Review-002 §3][r2] | P3 | 否，限已验收范围 | 披露有限集合。新增受影响作品或另批扩大支持时，再用漏例、邻件、同装实例和独立样本验证。 |
| TR-03 · 作者数据容量与失败隔离 | Closed | 超预算、分配失败或坏文件触发有界拒绝或保留旧预览。极端情况可按目录回滚或使整批绘制回退到原件。 | [正式结案][close]、[预算][budget] | 已结案（原 P1） | 否 | 向作者说明额度、失败状态和重试方式。保留已验收的健康目标与失败重载用例。 |
| TR-05 · 长错误日志 | Closed | 开启诊断时，过长路径、键名或错误原因曾可能触发 CRT 终止。已验收有界日志和分配失败诊断。 | [正式结案][close]、[实施记录][budget] | 已结案（原 P2） | 否 | 后续候选沿用日志开关、长路径及失败可定位的回归用例。 |
| TR-06 · 阴影与受影面 | Deferred | 主画面形变时，阴影沿用基础轮廓。历史 D16 输入和深度变化证据尚未覆盖最终接收面。 | [原审查 §6][r1]、[兼容性结案][compat] | P3 | 否 | 首版披露限制，保留长期投影目标。另获授权时按实例及同版权重、视口深度、同姿态受影面与归零分别验收。 |
| TR-08 · 实际作品帧时与内存 | 基础测量已验收，保留性能待办 | 此前 V3 基线的 Kaguya 同场景下，整套插件启用后初始全零的平均 FPS 比 P0 低约 6.8%。本次实际使用未见可重复且明显妨碍使用的问题。 | [已验收的性能对照基线](../MHWI-BlendShapeResearch/docs/report/TR-08-kaguya.md)、[Review-002 §3][r2]、[容量结案][close] | P2 | 否，首版性能测量要求已完成 | 保留整套启用的基础开销、归零后潜在冗余处理、合法重载后的瞬态长帧及短期内存增长、大量形态键的面板显示成本。单次重载不足以判断泄漏。 |
| TR-09 · 面板呈现队列 | Open | 若 ResizeBuffers1 更换队列，面板可能仍向旧队列提交。受测设置中尚无触发记录。 | [Review-002 §3][r2] | P2 | 条件性，仅受支持操作可复现并影响随包面板时 | 记录触发设置。若复现，以双队列宿主验证面板资源退役、提交归属和原生 Present。 |
| IB-001 · 共享索引缓冲 | Deferred | 旧男性 001 的四笔绘制使用大资源中的索引区间。即使 VS 命中，也缺少该区间上传来源和寿命的充分证明。 | [冻结问题记录][issues]、[兼容性结案][compat] | P3 | 否 | 保留原生回退。确需支持时，用正确与错误偏移、覆盖写和资源代验证区间唯一性。 |
| 原版采样 S04、S06、S16 | Deferred | S04 仅作者样本有独立正例。S06 缺对应存档外观。S16 已观察邻接基础腕部，目标 Burn 绘制未确认。 | [采样结果][samples]、[冻结问题记录][issues] | P3 | 否 | 三项分别保留原版缺口。取得相应外观且有具体产品需求时再决定补采。 |
| 穿戴驱动的按需加载 | Deferred | 预加载使未穿戴装备占用驻留预算。安装多套大作品时，合法目标也可能因剩余额度不足被拒绝。 | [阶段 A §5、7][phasea]、[正式结案][close] | P3 | 否 | 收集安装规模和拒绝实例，再决定是否单列轻量登记、按穿戴后台加载及换装冷启动语义。 |
| 启动时机、实例与资源重建的证据边界 | Deferred | 很早创建的 PSO 可能缺观察记录。穿戴快速 A→B→A、并行 DIRECT 队列、交换链或设备重建的结果缺少完整实证。S05 修复前的首次拒绝点仍未知，修复后的受测路径已验收。 | [原审查 §7][r1]、[Review-002 §4][r2]、[兼容性结案][compat] | P3 | 否，现有范围 | 保留已验收的正常冷启动和隔离对照。仅在支持环境出现可重复漏绘、误选或中断时核对对应条件。 |
| 通用渲染候选 Q-063 | Deferred | 独立候选仍缺启动及实机绘制验收，扩大支持时需另行评估。 | [原审查 §2、4、9][r1] | P3 | 否 | 保留候选历史。扩大范围获批后再看其启动、成员完备与资源退役条件。 |
| 结案接受的验证缺口 | Deferred | 两次外部文件观察之间仍可发生变化。失败重载当时缺数字句柄，后续合法重载另有记录。男性 S15 双权重帧有 GPU 证据，缺当帧人工外观观察。历史 Kaguya 同摘要五件套缺失。 | [正式结案][close] | P3 | 否 | 引用原证据并注明适用作品与场景。新作品的外观由作者判断，实际游戏内存测量归 TR-08。 |

## 作者使用与发布交付

| 名称 | 状态 | 影响及触发条件 | 证据或规划依据 | 建议优先级 | 阻塞首版 | 后续方向 |
| --- | --- | --- | --- | --- | --- | --- |
| 作者端到端使用 | Accepted（M2 有限范围） | 负责人按实际习惯试用 Kaguya，反馈面板调节与运行时正常，未见明显使用障碍。原计划各步骤缺少的独立证据仍留空。 | [作者反馈](../MHWI-BlendShapeResearch/docs/task/M2-author-use.md#实际作者试用反馈)、[导出器说明][author]、[产品说明][readme] | P2 | 否，M2 已结案 | M3 使用拟发文件完成必要的最终安装及使用检查。 |
| UX-01 · 选择性导出 | Accepted | 作者可为各网格分别选择进入游戏的键，保留工程中的制作用键。 | [负责人验收、源码及体验包](../MHWI-BlendShapeResearch/docs/task/M2-author-use.md#ux-01-选择性导出)、[作者操作说明][author] | 已结案 | 否 | 负责人已用 Kaguya 工程实际体验，认可现有离线验证和实际使用结果，免于追加专项测试。 |
| UX-02 · 形态键文件合并及命名 | Accepted | 每个 MOD3 配一份同基名 V4，保留子网格独立选择、几何配对和重载。 | [已批方案](../MHWI-BlendShapeResearch/docs/task/UX-02-design.md)、[候选与离线验收](../MHWI-BlendShapeResearch/docs/report/UX-02-V4.md) | 已结案 | 否 | 作者工具 0.12.1 和 helm004 四项 V4 实机通过，首版 V4 格式已冻结。 |
| UX-03 · 面板独立发展 | Open，方向已确认 | 保留当前面板作公开 API 测试与功能验证工具。功能完善与外观优化独立安排。 | [作者反馈](../MHWI-BlendShapeResearch/docs/task/M2-author-use.md#实际作者试用反馈) | 独立排期 | 否，限面板完善与美化 | 影响核心验证的面板正确性问题仍按实际影响处理。 |
| 面板与 API 使用 | Open | 切换子网格、其他调用方写入或重载后，作者需要读到正确的当前值，并能处理旧选择和失败状态。 | [面板说明][panel]、[API][api]、[C++ 示例][example] | P2 | 是 | M3 针对拟发组合复用已有面板与示例互读、批写回执、失败保旧、修复重试和成功重载后重取选择的证据，按最终安装与使用需要检查。在正常作者流程中一并观察多目标联动的可见跳变或意外原生回退，按 TR-02 条件评估。 |
| 作者发布包和使用说明 | Open | 现有 README、插件说明和示例分别覆盖部分步骤，作者仍需能从同一入口完成首次安装、试用、更新和卸载。 | [产品说明][readme]、[作者工具][author]、[面板说明][panel] | P2 | 是 | M3 备齐可用包、配套工具获取方式、安装/卸载/更新步骤、作者教程和 API 示例。列明有限支持、容量、阴影、重载边界及已知问题。 |
| 第三方依赖及分发条件 | Open | 面板依赖 Dear ImGui、SafetyHook、Zydis，运行依赖 Loader。作者工具、示例资产和可选插件的去向取决于实际分发范围。 | [面板依赖][panel]、[作者工具许可][license]、[产品说明][readme] | P2 | 是，针对拟分发物 | M3 逐件确认版本、来源、许可证及随包声明，区分随包文件和外部获取项。分发条件未确认的文件交负责人决定。 |
| 拟发文件身份与有限回归 | Open | 更换 DLL、面板、工具或样例后，旧验收对应旧文件。离线入口缺真实 Shader 夹具时会跳过项目，默认入口也只覆盖部分扩展路径。 | [Review-002 §4.2、6][r2]、[里程碑回归入口][compat]、[结案身份][close] | P2 | 是 | M3 记录候选提交、DLL 和样例摘要、工具版本及实际加载身份。按变化复用离线宿主、真实夹具/扩展入口与有限实机，核对冷启动、非零、归零、同装隔离及失败恢复。列明已跑、跳过与影响。 |
| 版本与发布批准 | Open | 测试版名、分发对象及内容尚待确认，开发基线尚未发布。 | [路线图](ROADMAP.md)、[负责人迭代原则][close] | P2 | 是 | M4 由负责人批准具体版本、分发清单及候选。发布后按反馈中的作品、环境、复现条件和影响安排迭代。 |

[r1]: ../MHWI-BlendShapeResearch/docs/review/2026-12-03-technical-review.md
[r2]: ../MHWI-BlendShapeResearch/docs/review/post-compatibility-technical-review.md
[compat]: ../MHWI-BlendShapeResearch/docs/report/Compatibility-Milestone.md
[close]: ../MHWI-BlendShapeResearch/docs/report/TR-03-05-closure.md
[six]: ../MHWI-BlendShapeResearch/docs/report/Report-006B.md
[budget]: ../MHWI-BlendShapeResearch/docs/report/TR-03-05-phase-B.md
[phasea]: ../MHWI-BlendShapeResearch/docs/report/TR-03-05-phase-A.md
[issues]: ../MHWI-BlendShapeResearch/data/task004/issues.json
[samples]: ../MHWI-BlendShapeResearch/docs/report/Report-003.md
[author]: ../MHW-Model-Editor-BlendShape/README.md
[license]: ../MHW-Model-Editor-BlendShape/LICENSE.GPL
[api]: runtime/include/equipment_api.h
[example]: examples/equipment_client.cpp
[panel]: panel/README.md
[readme]: README.md
