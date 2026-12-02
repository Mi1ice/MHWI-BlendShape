# 路线 D 离线候选

本分支从 EXP-066 的 `8223a5b885193d8f261f758c7d9cc2b25d74ff02` 派生。候选在 Steam Build 15539686、D3D12、LOD 0 的范围内，按公开 API 已支持的身体、腕、腰、头、腿和作者文件中的全部键工作。公开导出、面板及 V3 格式保持原样。此构建仅供研究验收。**Q-063 阻断发布。**

## 构建与复核

本版保留 EXP-089 的 E9/FF 回执并新增 Windows 分配观测，**仍使用原搜索策略**。两个真实 Windows 宿主均证实原库可能返回 NO_MEMORY_IN_RANGE，而该窗口实际可预约。没有修复游戏位点安装，也没有相邻 +11 的真实补丁范围验收。仅供诊断代码复审。

输入清单 `runtime/src/candidate/dependency-lock.json` 固定原始 SafetyHook、Zydis 文件及差异摘要。`runtime/dependencies/prepare.ps1` 在每个输出目录复制六个上游文件、应用补丁并校验生成的源码。共享依赖保持不变。干净输出应产生相同 DLL；只修改准备逻辑时也应重新核对。

```powershell
./runtime/build-candidate.ps1 -Output ./build/exp092-review
./runtime/test/owned-hook/run.ps1 -Build ./build/exp092-review -Output ./build/exp092-tests
./tools/test/candidate-close.ps1 -Output ./build/exp092-close-test
```

宿主从同一组诊断构建对象链接，验证普通自有函数的 E9、单独测试对象触发的真实 FF、两种失败对照、普通不可执行预约。测试注入不进入 DLL。日志中 `hook prepared` 记录准备方式、跳板地址和保存长度；`hook installed` 在生产创建返回后记录该位点的启用状态。渲染就绪仍以启动终态为准。

`near` 记录每次有距离限制的分配。前 8 次查询、前 8 次系统申请保存明细，超出时标记 truncated，计数继续。checked_legal 仅计实际走到申请、通过原距离检查且粒度及区域大小均合适的候选，不统计跳过的地址。内层收集不做 I/O，外层释放分配器锁后才写日志。空闲区域的 AllocationBase 是原始观测，不能把它当作区间起点。library_result 记录库的终态，query_failures、allocation_failures 和对应 Win32 字段区分系统调用失败。

现场收尾使用 `./tools/candidate-close.ps1 -SessionDir <本次现场目录>`，需要同一目录的 process.json、session.json 与 runtime.log。它核对 PID、映像路径和创建时刻的 UTC ticks。close-finish.json 与 close-status.json 分别记录 not_sent、sent 或 unknown，handled 另记处理回执。回执迟到时用同一目录恢复，已发送或结局不明的 finish 不会再发。归档的 EXP-091 脚本保留历史原貌。

在带 x64 MSVC、Windows SDK 的开发者 PowerShell 中，从本仓库根运行以下命令。默认产物在 `build/render-candidate`。正式构建入口仍是 `runtime/build-equipment.ps1`。

```powershell
./runtime/build-candidate.ps1
./runtime/test/run-candidate.ps1 -Chunk $Chunk -Build (Resolve-Path build/render-candidate) -Output $NewOutput
./runtime/test/run-offline.ps1 -Chunk $Chunk -Runtime (Resolve-Path build/render-candidate) -Output $ExistingRegression -Python python3.12
```

`$Chunk` 指向已有原版 MOD3 提取目录，两个输出均应为离线证据目录。增加 `-PrivateManifest` 并传入研究仓库 EXP-066 的 `assets.csv`，可按哈希在离线目录复验 004。不要将输出设为游戏目录。独立测试进程使用 WARP，不加载游戏。编译依赖为 SafetyHook 0.7.0、Zydis 4.1.0 和 RenderDoc 1.47 的应用头文件。构建器会核对文件摘要，可用 `-Dependency`、`-RenderDocInclude` 指定本地目录。前两者的下载来源及逐文件摘要在 `src/candidate/dependency-lock.json`。候选运行不要求加载 RenderDoc。

## 接入边界

- 从装备目录、原版索引或替换 MOD3 完成 V3 配对。在游戏自然加载的同一次调用中登记原 VB 与随后存入的 IB，保留有界的完整基础 VB。检查穿戴所有者、加载代、LOD 0 到物理记录的映射、范围、位置摘要和记录索引上传凭证。
- 双根槽连续轮换时，在生产边界一次读取所有目标的权重。内容包含完整向量、穿戴代、模型加载代和作者修订。出生、发布、prepare 和 Worker 票据传递逻辑内容号。多个目标共享一次 prepare 时按目标分别建立工作预留。第一笔已知生产选取会一次检查已知目标的上传状态。缺项或未就绪锁定本组原件。
- Draw 用来源票据与实际列表、调用帧、原始 VBV/IBV、索引参数和真实 PSO 的 POSITION0 输入布局核对。取得录制租约后，仅暂换 IA 槽 0，调用一次原始 Draw，随即恢复原视图。保留原生谓词、IB、着色器、参数及其他槽。候选只安装这个 Draw 入口，旧逐绘制分类与双分支不会再次作用于同一笔绘制。未识别的布局不能开启换绑。
- 每个新内容先取得唯一上传操作和占用代。实际上传、原生 Execute、Signal 以及生命周期通知在共享状态锁之外执行。工作预留须有本批的逐笔移交和 Worker 返回。Close 后租约继续保护可重提列表。成功 Reset 或可信最终 Release 封闭录制代。每次 Execute 独立建立转发持有，随后转交实际队列的完成义务。上传结果不明或来源歧义时保留资源并停发。
- 已冻结组首次取得的内容不会因 API 新写入而改变。服务目录淘汰后，迟到票据不能读其他内容。已发生形变再出现原件属于混版失败。停发只限制后续接纳；已经执行的绘制无法撤回。
- 成功重载会更新作者目录并使旧选择句柄失效。后续生产组读取新修订。仍有有效票据的旧组通过冻结会话兑现原作者数据和完整权重，录制时继续核对穿戴、模型加载代、实际绑定及租约。候选 WARP 宿主用隔离文件调用公开重载，覆盖相同内容和修改 delta 两种文件，各自在首笔前和两笔之间重载。每次均核对旧组两笔、新组一笔、相邻原件、完整私有 VB 及双队列完成。

## 容量及退化

| 项目 | 硬上限及处理 |
|---|---|
| 目标身份 | 每组最多 16 个已配置记录，全进程保留最多 16 个非零目标会话。004 有 11 个作者记录。没有固定的部位配额。换装、重载、作者修订会产生新身份，旧会话不移交，额度耗尽后停发。 |
| GPU 私有缓冲 | 每会话 3 个 VB、1 个上传缓冲，分别最多 48 和 16 个。按设备分配大小累计最多 256 MiB。队列、驱动和原有运行时的分配另计。 |
| CPU 数据 | 自然模型登记最多 16 项、64 MiB 基础数据，单个 VB 最多 16 MiB。保留的会话作者键与基础数据有效载荷保守累计最多 512 MiB，共享基础也计入。该数值不包含正式 V3 目录、容器和驱动开销。 |
| 来源和服务 | 8 个生产组查询位置，每会话 8 份有界服务记录、16 个工作批、每批 8 个成员和 8 个 Worker，16 个可重提录制代、2 条实际使用队列。双根槽来源表限制 2,048 个节点、8 个批次。超额或异常不扩容。 |

默认不循环覆写已经使用过的槽。研究候选的循环路径须在另行授权的实机验收中单独启用，开关为 `MHWI_CANDIDATE_REUSE=1`。WARP 在受控队列和列表上启用了该路径。收尾不释放无法证明安全的资源。

## 未来获准实机时使用的验证工具

指定独立的 `MHWI_OBSERVER_LOG` 路径，设置 `MHWI_CANDIDATE_TRACE=1` 可保存逐笔生产与消费、调试标记及各目标的资源账本。通过同一用户会话内的具名事件请求状态，公开装备 ABI 不增加控制导出。

```powershell
./tools/candidate-control.ps1 -ProcessId $GamePid -Command status
./tools/candidate-control.ps1 -ProcessId $GamePid -Command capture
./tools/candidate-control.ps1 -ProcessId $GamePid -Command finish
```

捕获命令向已加载的 RenderDoc 请求相邻两帧。控制线程从请求开始时的捕获索引跟踪两项，逐份检查文件存在并记录索引与完整路径。两份均保存才记录 `capture complete`。在途时仍响应 status 和 finish，重复 capture 会返回 `reason=in_flight`。30 秒到期会记录已保存数量和缺失索引。离线回归用 RenderDoc API 替身和临时文件验证两份立即到齐、第二份迟到、两种超时和拒绝重叠，另测无 RenderDoc 时请求未发出。真实捕获仍待实机授权。

收尾停止新组，控制线程继续接受查询，记录工作批、录制租约、转发持有、上传及各队列最后义务与实际完成值。一次完成采样只说明当时已经登记的资源使用；不能证明所有未来绘制均已出现。GPU 验收还要独立枚举实际绘制、实例、原生谓词、绑定、管线及深度写入。标记仅用于定位。

## 尚未验收

本候选没有游戏内采样。真实引擎的跨部位出生与移交、不同布局的 PSO 可见性、同装展示台排除、三个 D16 的实际输入与深度、真实 RenderDoc 落盘及进程退出前的终态完成记录，都需对这一份 DLL 单独验收。严格整组成员完备性仍未证明。不得据此合并正式 Release。

## 006b3ba 女性 014 启动预检修正

旧进程已加载固定 DLL 并能枚举装备，控制列表和 DIRECT 提交观察成功。源码和日志能确定旧启动线程返回了 0，而来源安装未完成。COPY 队列创建、COPY 提交观察、队列创建 Hook 和 lineage 安装之间缺少回执，首个失败条件仍未知。未更改版本或位点签名。

启动工作线程现在先读取 TRACE 和 REUSE。关键步骤独立记录结果，跳过项标为 `skipped`。签名不符记录进程内 RVA、期望和实读字节，Hook 失败记录库错误。控制服务可在渲染被拒绝后提供 status。线程和三个事件均需成功才算控制就绪。只有原有渲染条件和控制服务都就绪时，工作线程才返回 0 并开放权重写入。查看 `candidate startup_terminal` 和 status 的 `startup_status`，分别核对 `equipment_ready`、`sources`、`control_ready`、`runtime_ready` 与 `first_failed`。控制本身不可用时从启动日志核对错误。未配置可写日志时，启动诊断发往 Windows 调试输出。

`run-candidate.ps1` 包含生产启动编排的 15 个独立 WARP 用例。设备、列表、队列、状态事件和公开写入使用实际实现，游戏穿戴、指令签名和游戏位点 Hook 结果由宿主提供。另在独立 PowerShell 进程加载交付 DLL，验证真正的启动线程拒绝未知 EXE 后仍可查询。新构建仅经离线验收。Q-063 的发布阻断保持。
