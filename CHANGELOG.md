# MHWI BlendShape 变更记录

## Unreleased

以下成果已进入本地开发基线。首个作者测试版运行时版本确定为 v0.1.0-alpha.1，计划通过 GitHub Releases 分发。Blender 工具由负责人另行提供。

- 修复必要 Hook 安装失败后仍可接受权重写入的问题（TR-04）。首次失败会关闭本进程后续的形变启用、权重写入及预览重载。读回值仍是此前接受的请求权重，实际绘制可能已回退到原形。已决定启用或已提交的 GPU 工作可正常完成；恢复需完整退出并重启游戏。[验收范围与使用限制](../MHWI-BlendShapeResearch/docs/report/TR-04-closure.md)

- M2、UX-02 已获负责人正式验收。首个作者测试版功能范围与 V4 格式已冻结。Blender 作者工具 0.12.1 支持逐对象选键，每个 MOD3 联合导出一份同基名 V4。正式校验器及运行时仅支持 V4，按 LOD 0 子网格校验几何身份。可选 API 测试面板和现有公开 C API 可按装备、子网格和键调节权重，支持连续形变及归零。重载已成功加载的子网格时，同名键延续原权重。[产品说明](README.md) · [面板](panel/README.md) · [API 契约](runtime/include/equipment_api.h)
- 计划内装备兼容性研究已验收。新增 13 个主画面顶点着色器签名。在 Steam Build 15539686、DX12 的受测 LOD 0 场景中，两个正式三态组的 54 笔玩家目标绘制和 66 笔对照通过。支持范围限于结案记录中的装备、画质和路径，阴影继续沿用基础轮廓。[兼容性结案](../MHWI-BlendShapeResearch/docs/report/Compatibility-Milestone.md)
- TR-03、TR-05 已在批准范围内关闭。运行时与校验器对作者数据执行固定容量检查，运行时对注册及重载失败实施回滚，并能在长路径、长诊断和分配失败时返回有界诊断。两阶段及 BR-01～BR-07 已验收，G1～G3 有限实机记录覆盖普通冷启动、失败重载与恢复、代表性实际绘制。[正式结案与接受的限制](../MHWI-BlendShapeResearch/docs/report/TR-03-05-closure.md)
