# 自动表情模块

模块从标准骨骼姿态按需计算几何测量、下颌与分唇、左右眼闭合强度及显式绑定目标的权重。[正式 Panel](../panel/README.md) 已通过[受测场景的实机验收](#正式-panel-实机验收)。 [架构](../docs/architecture/FacialExpression.md) · [技术规范](../docs/standards/FacialExpression.md)

## 原生数据层

| 文件 | 职责 |
| --- | --- |
| `native/FacePoseCapture.hpp` | 捕获同一次真实玩家面部更新中的局部姿态、外观与动画过渡数据，校验来源和样本时效。 |
| `native/FacePose.hpp` | 核验真脸身份、骨骼映射和层级，解码局部平移、旋转、比例及有效分量。 |
| `native/FaceAppearance.hpp` | 通过原生端点和已配对的过渡缓存还原统一参考外观下的动态姿态，输出分量有效位及父链覆盖。 |
| `native/Memory.hpp`、`native/Player.hpp`、`native/SupportedImage.hpp` | 提供受保护的内存读取、目标身份值及游戏映像校验。 |

会话将快照中的目标代号和角色地址交给 `FacePoseCapture::SetTarget`。独立使用时同样需要显式提供目标，停用时清空。实机输入以 `FacePoseCapture::Latest` 的返回值为准。仅当返回 `Ready` 或 `Partial` 且来源模型符合参考数据时，才将同次更新的 `update.standard` 交给几何层。调用方保留帧元数据。过期、重复序号和身份变化由输入端处理。

## 几何特征层

| 文件 | 职责 |
| --- | --- |
| [geometry/Reference.hpp](geometry/Reference.hpp) | 保存 `f_face000` 的固定参考骨链、点位依赖及蒙皮数据。 |
| [geometry/Geometry.hpp](geometry/Geometry.hpp) | `Evaluate` 按点位掩码计算所需骨链和稀疏蒙皮，返回头部绑定空间坐标 `headMm`。 |
| [geometry/Eyes.hpp](geometry/Eyes.hpp) | `EvaluateEyes` 按角色左、右眼请求，分别返回 `innerMm`、`centerMm`、`outerMm` 和等权 `meanMm`。 |
| [geometry/Mouth.hpp](geometry/Mouth.hpp) | `EvaluateMouth` 按项返回齿间距 `toothGapMm`、下颌开向角 `jawPitchDeg` 和中央唇隙 `centralLipGapMm`。 |

在调用方确认输入可用后，可以从同一份标准姿态取得双眼和口部测量。

```cpp
namespace g = facial_expression::geometry;
const auto eyes = g::EvaluateEyes(update.standard, {true, true});
const auto mouth = g::EvaluateMouth(update.standard, {true, true, true});
```

请求项默认关闭。逐项检查 `status`，只有 `g::Status::Valid` 时才读取 `value`。故障定位可查看 `failedFunction`。间距按上点 Y 减下点 Y 计算，保留零和负值，单位 mm。下颌角为 F372 相对 F373 的局部角度，单位为度。任一眼的三处睑隙全有效时才返回该眼均值，其他有效项仍可单独使用。

## 语义信号层

使用 [semantic/Signals.hpp](semantic/Signals.hpp) 从语义请求取得所需测量项。对同一份已准入的标准姿态求值。

```cpp
namespace s = facial_expression::semantic;
namespace g = facial_expression::geometry;
constexpr s::Request request{true, true, true, true};
constexpr auto need = s::RequiredGeometry(request);
const auto signals = s::Evaluate(request, g::EvaluateMouth(update.standard, need.mouth),
                                 g::EvaluateEyes(update.standard, need.eyes));
```

逐项检查 `signals.jawOpen`、`signals.blinkLeft`、`signals.blinkRight` 和 `signals.lipOpen`，仅在 `status == s::Status::Valid` 时读取 `value`，包括有效的 0。未请求为 `NotRequested`，缺少对应标定为 `Unsupported`，缺项或骨链不完整为 `Unavailable`，身份错配、退化或非有限输入为 `Invalid`。两类故障并存时返回 `Invalid`。

`blink.L/R` 采用 [C2](../docs/standards/FacialExpression.md#86-左右眼闭合强度)。每侧仅依赖自身的 `innerMm`、`centerMm`、`outerMm`，不读取 `meanMm`。任一点不可用只影响对应侧。已接受 Action 107 右眼开眼末步变化量 0.034966 低于研究门槛 0.04 的偏差。实机需关注微小残隙饱和、近似姿态的强度分歧及眯眼歧义。[迁移回归与原始失败记录](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/SemanticSignalLayer-03A.md)

`jawOpen` 采用 [linearOnset](../docs/standards/FacialExpression.md#85-下颌打开强度)，只需齿间距和开向角。计算不读唇隙、历史或目标键。低角度大位移饱和端点缺少独立验证，部分回闭过渡可能短暂保持 1。牙列位移和下巴运动冲突时，输出可能无法反映预期的开合强度。当前只验证了女性参考域的离线回放。

`lipOpen` 只表示中央分唇程度。单独请求 `{false, false, false, true}` 时仅测中央唇隙。原有三项初始化仍保持分唇关闭。事件槽 `co03-4:89` 闭唇时 `lipOpen` 约为 0.000944，下颌和完整张嘴键均为 0。验收保留这一偏差和原标定端点。[分唇标定](../docs/standards/FacialExpression.md#87-中央分唇强度)

## 表情映射层

[Mapping.hpp](mapping/Mapping.hpp) 中的 `Profile` 保存显式绑定。示例假定已有目标原路径 `model` 和同次准入的标准姿态，沿用上文的 `s` 与 `g`。

```cpp
namespace m = facial_expression::mapping;
m::Profile profile;
profile.Bind({{3, 2, model, "blink_L"}, m::Rule::BlinkLeft});
profile.Bind({{3, 2, model, "vrc.v_aa"}, m::Rule::MouthOpen});

const auto q = profile.RequiredSignals();
const auto geometry = s::RequiredGeometry(q);
const auto frame = s::Evaluate(q, g::EvaluateMouth(update.standard, geometry.mouth),
                              g::EvaluateEyes(update.standard, geometry.eyes));
for (const auto& binding : profile.Bindings()) {
    const auto result = m::Evaluate(binding, frame);
    // Only Valid has a usable weight, including zero.
}
```

按部位、LOD 0 子网格序号、模型原路径和 UTF-8 键名绑定。示例中的目录仅为历史样例。调用方需检查 `Bind` 的 `Added`、`Duplicate`、`Conflict` 或 `Invalid`。已存在的目标不会被覆盖，更换规则先 `Unbind`，编辑后重新取得只读视图和请求。绑定不代表目标通过装备准入。

| 映射规则 | 所需信号 | 峰值为 1 时的目标权重 |
| --- | --- | --- |
| `BlinkLeft` | `blink.L`（角色左眼） | `signals.blinkLeft.value` |
| `BlinkRight` | `blink.R`（角色右眼） | `signals.blinkRight.value` |
| `JawOpen` | `jawOpen` | 下颌强度 |
| `LipOpen` | `lipOpen` | 中央分唇强度 |
| `MouthOpen` | `jawOpen` 与 `lipOpen` | 两项有效强度的较小值 |

每键先检查所有依赖，再把表中结果乘以该键的 `peak`，取值 (0,1]，默认 1。仅当 `result.status == s::Status::Valid` 时读取 `result.weight`，包括有效零。联合规则遇到多种失效时按 `Invalid`、`Unsupported`、`Unavailable`、`NotRequested` 的顺序报告。

同一信号可以绑定多个目标，每个目标只接受一条规则。模型可只绑定部分键。含下颌的完整张嘴键与独立下颌键若形变重叠，应择用。映射不读取目标目录、不保存接管前的权重、不写入 Runtime。

## 执行适配层

[execution::Session](execution/Session.hpp) 由单个普通工作线程持有。宿主从同一 Runtime 解析 `EquipmentApi` 的七项导出（含 `MHWI_GetCharacterSnapshot`），准备一个已安装的 `FacePoseCapture` 和复用的 `PoseUpdate`。在同一线程处理配置编辑和手动写入，按需调用下列入口。

```cpp
facial_expression::execution::Session session(api);
session.Bind(binding);  // 检查 BindResult，规则与 Profile 相同
session.Enable(true);
session.Update(capture, scratch);  // 活跃时每轮一次
```

以上为独立宿主入口。Panel 的 Worker 在每轮发现时调用 `Select`，交付同轮快照或明确失败。目录变更时 `ResolveBinding` 同步配置选择、基线资格和当前索引，随后 `UpdateSelected` 只处理已核验的穿戴。Panel 的[装备绑定和全局开关](../panel/README.md#自动表情)可跨重启保存。独立宿主的 `Bind` 成功即授权对应目标键。启用后，会话在指定装备部位核对当前穿戴与选择句柄，按模型路径、LOD 0 子网格序号和唯一键名匹配。只应绑定五部位装备中以形态键表达局部表情的网格。系统不自动分类蒙皮，也不支持同网格混用局部表情骨与自动形态键。

- 只对新鲜、同源的标准姿态求值。首次批写接受后保留原请求值。有效零继续控制。普通写失败等下一份新有效姿态，`NoUpdate` 不重放。关闭、解绑和输入失效会触发原值恢复。
- 同穿戴重载后按名称重新定位键，沿用接管前的原值。独立宿主在会话内保留绑定，Panel 卸下时移除活动项，重穿时按配置加载。换回匹配模型后，收到有效新姿态即可重新接管，原值从当前穿戴读取。
- 调用 `Unbind(target)` 或 `Enable(false)` 后继续更新。恢复重试无需新姿态。`HasControl()` 返回 true 表示仍有受控或待恢复记录。穿戴长期不可查时它也可能一直返回 true，无法据此区分写回失败和身份未确认。确认换装或删键后作废旧记录。异常退出无法保证恢复。
- 同一宿主提交手动编辑前须核对当前选择并检查 `Controls(wear, target)`，返回 true 时拒绝编辑。Panel 已执行此检查。其他客户端仍可写共享请求值，验证时须保持同键单一写入方。
- 通过 `Entries()`、`Last()` 读取逐键状态和姿态诊断。只读视图在会话变更前使用。可向 `Update` 传入可选的 `Timing*` 累加读取、求值及批写次数与耗时。

Runtime 接受恢复请求后，会话释放该键。宿主核对当前目标并确认 `Controls(wear, target)` 返回 false 后即可允许手动编辑。实际绘制仍受[多网格帧采样](../docs/architecture/Overview.md#权重与绘制)约束。逐键隔离的失败分类、控制状态的可见性和缺少绘制时的恢复风险见[审查记录](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/ExecutionAdapterLayer-results.md#6-需求与正确性审查)。

## 验证范围与复现

### 无资源回归

在产品仓根目录的 VS x64 开发者 PowerShell 中运行[下颌](test/jaw_open.cpp)、[左右眼](test/blink.cpp)、[分唇与联合规则](test/lip_open.cpp)、[目标绑定](test/mapping.cpp)和[执行重试](test/execution.cpp)五组测试。

```powershell
New-Item -ItemType Directory -Force build/expression | Out-Null
foreach ($name in 'jaw_open', 'blink', 'lip_open', 'mapping', 'execution') {
    cl.exe /nologo /MT /utf-8 /O2 /EHsc /std:c++latest /W4 /WX "facial_expression/test/$name.cpp" "/Fobuild/expression/$name.obj" "/Febuild/expression/$name.exe"
    if ($LASTEXITCODE) { throw "compile $name" }
    & "./build/expression/$name.exe"
    if ($LASTEXITCODE) { throw "$name regression" }
}
```

在并排的研究仓也可以运行 `./tools/FacialExpressionRe/ExpressionMappingLayer/run.ps1 test`，调用同一组测试。

### 执行适配层离线验收

产品提交 `1d02f16` 在独立宿主中通过接管、恢复、重载、换装及故障回归。从标准姿态到 Runtime 请求共核对 1,953,104 组输入，覆盖 16 种请求组合。另用 Kaguya 头部和 Lazuli 身体的三个网格核对八键读回及 48 次 WARP 深度和颜色绘制。

八键重复序号、新姿态同值和变值批写的离线耗时中位数分别为 0.2、2.0 和 8.0 µs。夹具预置穿戴，未计入真实采集、游戏内装备扫描或 GPU 帧耗时。[实验结果与计时条件](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/ExecutionAdapterLayer-results.md) · [研究仓复现步骤](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/ExecutionAdapterLayer-results.md#5-复现与证据边界)

### 正式 Panel 实机验收

2026-12-13，[Merge&Test](../../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/Merge&Test.md) 验收关闭。范围为 Steam Build 15539686、本地女性基础脸 `f_face000` 及本轮受测装备和动作。以下记录早于 [CS-EXP-003](../../MHWI-BlendShapeResearch/docs/task/FacialExpressionCutSence/Cutscene-003.md)，未覆盖直接绑定和换装后自动接管的新流程。

- [实机功能](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/MergeAndTest-01.md)覆盖多目标驱动、手动互斥、隐藏面板、重载、换装及场景切换。用户确认原生采集 Hook 创建失败后可在同一进程手动重试。自动重试的五档间隔和停止条件通过离线故障注入验证。
- [同穿戴补测](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/MergeAndTest-13.md)中，姿态自然过期和模拟一次来源失效均使 `blink_L` 恢复至接管前的 0.35 并解锁，新有效姿态到达后重新接管。未观察到游戏自然返回 `SourceLost`。
- [视觉复测](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/MergeAndTest-05.md#mt-exp-003--修复后视觉复测)中，用户在小屋休息、「摇头」和桑拿动作中均未见抖动。三次观察无同步逐帧采样。
- 已安装采集 Hook 后，关闭自动表情、单目标和三目标各测 30 秒，平均 Present 间隔分别为 4.8428、4.8391、4.8425 ms。另在单左眼场景补测回调、映射和批写分配，结果含探针影响。[非阻塞观察项](../../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/Merge&Test.md#十非阻塞观察项)

### 共用角色选择验收

2026-12-18，负责人确认选档与「移动至集会区域」菜单往返、快速切档与取消重进、画廊选档与过场、载入主存档后接管主角均无异常。此次未复现菜单切换时的闪烁，未同步测量内部时序。[标题场景选择规则](../docs/API.md)

2026-12-14，Steam Build 15539686，CIR 有条件验收通过。以下为配套 Runtime 与 Panel 的实机范围。

- 普通及画廊选档各完成 A → B → A，操作者确认可手动形变，未见效果串用。画廊选档自动表情跟随 A，两部[受测影片](#画廊过场验证范围)中主角入镜和返回选档均正常。
- 基地在线转离线后装备目录、手动调节和自动表情可用，原有绑定无需重新勾选。手动设为 1 的键归零。目标代号变化后，旧穿戴的原值和待恢复记录不能用于新穿戴。
- 启动即离线、多人同屏、展示架、任务场景和独立 Runtime 实机运行未覆盖。换装、重载、停用恢复在本轮仅做离线回归。未逐帧核对所有绘制归属或内部耗时。以上保留项不阻塞结案。

### 画廊过场验证范围

2026-12-14，Steam Build 15539686，正式仓 `5654226`。在本地女性基础脸支持范围内，头部 `f_helm004_0000` 的 LOD 0 子网格 0–3 各绑定 `BlinkLeft → blink_L`、`BlinkRight → blink_R`、`LipOpen → vrc.v_aa`，峰值均为 1。

- [画廊与读档恢复](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/Cutscene-02.md)通过。同一会话返回标题后保留 12 项绑定。进入画廊和重新读档后，匹配目标取得有效新姿态即可自动重新接管，无需重新选键。
- [同步画面核对](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/Cutscene-04.md)覆盖《横冲直撞的家伙们》和《挤身于三强之间》。13 段 `Incomplete` 后，前 12 次主角入镜前已接管全部目标。最后一次短暂接管后出现 `AppearanceChanged`，主角以背影返回时未恢复，直至淡出未再见正脸。可辨认表情的画面中未发现可归因于中断的停顿、跳变、错误复位或间歇失效。
- [本轮已结项](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/Cutscene-06.md)。上述两类诊断与任务过场兼容性均为非阻塞保留事项，等待实际使用反馈。任务内直接触发的过场缺合适存档，暂缓且未验收。结论不覆盖其他影片、装备或全片逐帧连续性。

### 表情映射与四路信号

产品提交 `44ec6ee` 已通过离线验收。对 58,378 份原动作、1,782 份事件动画和 61,909 份实机归档姿态逐一核对 16 种请求，原三路状态及有效值与扩展前逐项相同。八键纯映射耗时中位数为 20 ns，从标准姿态按绑定请求到八键输出为 1.834 µs。两项均为离线批量计时，未包含采集、装备解析、写入和绘制。

闭唇且开颌的 14 个明确样本全部来自 Action 328，完整张嘴权重均为 0。104:679 的下颌证据有歧义，完整键仍输出约 0.325，目标观感尚未实机确认。[映射验收、反例与复现](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/ExpressionMappingLayer-results.md)

### 上游分层验证

原生数据层由研究仓的 `MHWI-NativeFacePoseProbe.dll` 独立验证。历史实机验收覆盖 Steam Build 15539686、本地女性基础脸 `f_face000` 的受测外观、待机和原生动画过渡。 [原生数据层验收](../../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/NativeDataLayer.md)

在 VS x64 开发者 PowerShell 中，从并排的研究仓运行 `./tools/native-face-pose/build.ps1 -Dependencies $deps -Output $out`。脚本构建独立探针并运行已有的姿态与外观回归。第三方目录沿用面板构建中的 SafetyHook 依赖。 [验证脚本](../../MHWI-BlendShapeResearch/tools/native-face-pose/build.ps1) · [依赖目录](../panel/README.md#构建和回归)

几何层在 135 个有效 Action 的 58,378 个整数帧及 61,909 份实机归档姿态上完成完整网格对照。最终保留新内外侧眼睑点和原中央点。新点改善了近闭眼的跨动作排序，较大开口时左眼错序有所增加。眼球完全遮挡后睑隙仍会变化。离线计时未覆盖游戏内整条自动控制链。

在研究仓备好原版资源索引、归档、NumPy 和固定版动画工具后，运行 `./tools/FacialExpressionRe/GeometricFeatureLayer/validation/run.ps1`。脚本和数据保存在研究仓本地。 [几何特征层验收](../../MHWI-BlendShapeResearch/docs/task/FacialExpressionRe/GeometricFeatureLayer.md) · [验证结果与复现条件](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/GeometricFeatureLayer-04.md#6-复现)

首批三路语义信号于 2026-12-12 通过离线验收。正式仓 `9056c78` 在上述 120,287 份姿态上逐一核对 8 种请求组合，11 项几何测量值均与基线一致。另对 44,546 对归档样本核验同外观重复、跨外观和原生过渡表现。下颌另有 5 个事件动画槽的 1,782 帧验证，未用于眼睑语义评分。

迁移时分别对照了 [60,160 帧下颌结果](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/SemanticSignalLayer-02C.md)和 [240,574 个单眼结果](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/SemanticSignalLayer-03A.md)。该阶段的三路组合路径从生成测量请求到返回强度，离线单次计时中位数为 1.4 µs。复测仍有原因未明的孤立峰值。该阶段仅验证离线算法，后续实机结果见[正式 Panel 实机验收](#正式-panel-实机验收)。 [统一验证与复现](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/SemanticSignalLayer-04.md) · [扩展流程与实机关注项](../../MHWI-BlendShapeResearch/docs/report/FacialExpressionRe/SemanticSignalLayer-04.md#5-扩展性和后续实机关注项)
