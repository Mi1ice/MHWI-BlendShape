# MHWI 装备形态键 MOD

作者使用 MHW-Model-Editor-BlendShape 联合导出装备 MOD3 和相邻的 `MHWI_EQUIPMENT_V3` 形态键文件。本仓库的 DLL 从安装目录发现目标，提供穿戴枚举、独立和成组调权及手动重载。

支持环境为 MHWI Steam Build 15539686、D3D12 和 Stracker’s Loader。运行时构建使用 Visual Studio x64 和 Windows SDK。

## 五部位装备版

在 Visual Studio x64 开发者 PowerShell 中从仓库根目录构建。脚本将原版几何索引嵌入 DLL，默认产物为 `build/equipment/MHWI-BlendShape.dll`。可用 `-Output` 更改输出目录。绘制时使用游戏原生管线和装备形变顶点缓冲。[管线识别](runtime/src/equipment_draw_pipeline.h)

```powershell
./runtime/build-equipment.ps1
```

将构建产物安装为 `nativePC/plugins/MHWI-BlendShape.dll`。形态键文件放入对应装备的模型目录。启动时运行时从这些目录发现目标，原插件数据目录 `nativePC/plugins/MHWI-BlendShape/` 已停止扫描，其中的文件可以留在原处。[安装与重载](#装备子网格的安装与重载)

- 五部位装备 API 用于当前穿戴和键的枚举、权重读写、整组提交、手动重载及文件诊断。10 个装备函数沿用原签名和导出序号，`MHWI_EquipmentInfo` 保留原有的 112 字节布局。已编译且只调用这 10 个函数的插件可以直接使用新版 DLL。[装备接口](runtime/include/equipment_api.h) · [导出序号表](runtime/equipment.def)
- 五部位示例可分别编译成写入和独立读回的两个 DLL，第二个使用 `MHWI_SECOND_CLIENT`。两者都可以按导出键名调权。[装备示例](examples/equipment_client.cpp) · [离线构建](runtime/test/run-offline.ps1)
- FaceHairToggle 是可单独安装和构建的伴随工具。[使用与构建](FaceHairToggle/README.md)
- 可选的游戏内作者面板在 Del 打开时读取当前权重，支持滑块、精确输入和手动重载。[面板使用与构建](panel/README.md)

### 装备子网格的安装与重载

**V3 装备模型配对。** 把 `*.mhwishape` 安装到 `nativePC/pl/{f_equip,m_equip}/<装备目录>/{helm,body,arm,wst,leg}/mod/`。同目录的候选包括已安装的 MOD3 和原版几何索引中的模型，也可通过 `MHWI_PACKED_MODEL_ROOT` 提供解包原版模型。每条资源路径优先使用该路径上的替换 MOD3。启动时逐一比对指定 LOD 0 的物理记录、缓冲布局、按序位置与索引 SHA-256，唯一匹配才登记。文件可以改名。多个模型匹配一份文件、或多份有效文件匹配同一子网格时，相关目标停用，文件诊断列出冲突路径，其余目标继续使用。

**安装示例**

| 发布内容 | 安装位置（相对游戏目录） |
| --- | --- |
| 装备运行时 DLL | `nativePC/plugins/MHWI-BlendShape.dll` |
| 原版 014 锁甲的形态键 | 只将 `f_body014_0000-lod0-0.mhwishape` 放入 `nativePC/pl/f_equip/pl014_0000/body/mod/`，运行时使用原版几何索引校验 |

同一替换胸甲改装到 014 时，把 004 目录中的 MOD3 和配套 V3 复制到 `nativePC/pl/f_equip/pl014_0000/body/mod/`。把目标 MOD3 命名为 `f_body014_0000.mod3`，保留各 V3 文件的原名和内容。在独立安装目录中验证每个方案，确保目标模型配套的文件各有一份。

**离线检查。** 在 VS x64 开发环境先运行 `./runtime/build-equipment.ps1`，再用 `cl /EHsc /std:c++17 /utf-8 tools/check_equipment_shapes.cpp build/equipment/equipment.res bcrypt.lib` 构建包含同一原版索引的检查器。以下命令以 `nativePC` 为安装根目录。

- `check_equipment_shapes.exe nativePC` 枚举已登记的 V3 目标。传入装备目录中的配套文件路径时，会一并检查该目录内的其他文件以发现冲突。
- `check_equipment_shapes.exe nativePC --mesh pl/m_equip/pl001_0000/arm/mod/m_arm001_0000.mod3 0` 查询该模型的 LOD 0 序号 0。状态为 `loaded`、`unconfigured`、`unreadable`、`invalid` 或 `base_mismatch`。扫描中的任何故障都会写入标准错误并返回退出码 1。丢失目标信息的损坏文件可按文件诊断路径定位。

V3 使用 UTF-8 文本，首行字段如下。固定的 `0` 表示 LOD 0，`lod0` 是过滤 LOD 掩码后的序号。几何字段、哈希计算和每键的 `all`、`indexed` 位移编码遵循下文的逐字段定义。安装目标由父目录和模型提供。

```text
MHWI_EQUIPMENT_V3 0 lod0 record streamOffset verticesBefore indexBase firstIndex vertices indices vbBytes ibBytes stride positionsSHA256 topologySHA256 keyCount
```

[小型替换模型和双键 V3 生成器](runtime/test/replacement_v3.py) 随离线回归运行，保留生成的 MOD3、改名后的 V3 和逐点 float32 参考。

使用新版头文件编译时，将源码中的 `ChestInfo` 替换为 `MHWI_EquipmentInfo`，将 `struct ChestInfo`（含前置声明）替换为 `struct MHWI_EquipmentInfo`。三个字段 `generation`、`mesh_count`、`model_path` 继续沿用原有名称和偏移。使用已退役的 `MHWI_SetShapeWeight`（序号 20）的插件，须按当前选择句柄、子网格和键改用 `MHWI_SetEquipmentKey` 或 `MHWI_SetEquipmentKeys` 并重新编译。

旧胸甲 API 的九个函数已退役。使用这些函数的插件须迁移并重新编译。改用 `equipment_api.h`，调用 `MHWI_EquipmentAt(MHWI_BODY, &info)`，以返回的 `info.generation` 作为选择句柄。用 `MHWI_EquipmentMesh` 和 `MHWI_EquipmentKeyName` 枚举当前子网格的键，按名称匹配后以单项 `MHWI_SetEquipmentKeys` 提交，按 `MHWI_GROUP_*` 判断结果。用 `MHWI_GetEquipmentKeyWeight` 读回，用 `MHWI_EquipmentWear` 查询穿戴身份。手动重载使用 `MHWI_ReloadEquipmentPreviewChecked`，成功后重新枚举并按原键名选择。

在启动前将 `MHWI_EQUIPMENT_SAMPLE_DIR` 指向写入客户端的控制目录，第二个客户端使用独立的 `MHWI_EQUIPMENT_SECOND_SAMPLE_DIR`。以原版锁甲胸甲为例，从写入端的 `client.txt` 找到当前 `body` 选择句柄、子网格 0 和键名 `up`。若句柄为 5，向该目录的 `control.txt` 写入以下一行（UTF-8 无 BOM），将这个键设为 0.6：

```text
1 5 0 "up" 0.6
```

用实际句柄替换 5，每条命令使用递增序号。名称在当前子网格内精确匹配，保留空格，名称内的双引号写成 `\"`，反斜线写成 `\\`。可在读回端用 `1 5 0 0 read` 独立核对（键序号取读回端枚举结果）。写入日志的 `result=accepted`、`not_found`、`rejected`、`stale` 分别表示成功、没有同名键、参数或写入被拒、选择已过期。换装或成功重载后，重新查看枚举结果，选中目标后用新序号、当前句柄和原键名提交。失败重载会报告原因及仍在使用的上次预览。

每个外观的每个 LOD 0 子网格可安装一份多键文件。基础几何优先取游戏 `nativePC` 下同路径的 MOD3。无替换时使用构建内的原版几何索引；也可在启动前将 `MHWI_PACKED_MODEL_ROOT` 指向当前游戏解包得到的 `pl` 上一级目录，该目录在内置索引之前查询。几何依据缺失报告 `MHWI_DATA_UNREADABLE`，有依据但指纹或记录不同报告 `MHWI_DATA_BASE_MISMATCH`。[几何索引生成器](tools/index_packed_equipment.cpp)

覆盖已加载目标的安装文件后，调用 `MHWI_ReloadEquipmentPreviewChecked(handle, mesh)`，或向五部位示例的 `control.txt` 写入 `序号 reload 当前选择句柄 LOD0序号`。重载同目录 V3 时，运行时重读原文件，并用启动时为它登记的模型校验几何。成功返回 `MHWI_PREVIEW_LOADED`，同名键沿用原权重，新键从零开始。用 `MHWI_EquipmentAt` 获取该部位的新选择并按键名重新枚举，此时 `MHWI_EquipmentWear` 返回同一次穿戴的身份。返回 `MHWI_PREVIEW_RETAINED_*` 时，原选择仍能读写上次成功的预览，可修正文件后重试。`MHWI_PREVIEW_REJECTED` 表示当前选择不可用。[公开 API](runtime/include/equipment_api.h) · [V3 重载与换装回归](runtime/test/replacement_v3_client.cpp)

## Blender 导出

### 通用装备多键

1. 在 Blender 中安装并启用含 V3 联合导出功能的 MHW Model Editor。仓库复现使用 Blender 5.1.2 和插件提交 `e2e0eb4`。[插件仓库](https://github.com/Mi1ice/MHW-Model-Editor-BlendShape)
2. 在目标装备集合的 LOD 0 网格上制作相对 Basis 的命名键。在 **文件 → 导出 → MHW MOD3** 中选择该集合，勾选 **同时导出装备形态键 / Export Equipment Shape Keys**。将生成的 MOD3 和同次导出的全部 `.mhwishape` 一起放到目标装备模型目录。首次联合导出后保存工程，以便下次导出沿用配套文件名。
3. 在 VS x64 开发环境按上面的离线检查命令构建带原版索引的 `check_equipment_shapes.exe`。执行 `check_equipment_shapes.exe ROOT FILE [FILE ...]`，其中 ROOT 是配套基础模型的 `pl` 上一级目录。输出列出成功加载的外观、LOD 0 序号、物理记录、点数和键名。任一文件失败时退出码为 1，错误包含文件路径，其他文件继续核验。[三键样本](examples/m_arm001_0000-lod0-1.mhwishape) · [离线回归入口](runtime/test/run-offline.ps1)

形态键的作用域为部位、模型路径、LOD 0 序号。MOD3 v237 的记录宽 80 字节，保留 LOD 掩码最低位为 1 的记录，以 `lod0` 取其中一项，`record` 是它在原表中的下标。

- 顶点首字节相对 VB 为 `streamOffset + (verticesBefore + indexBase) * stride`。`vertices` 个记录各取开头 12 字节的位置（小端 float32 xyz），顺序拼接计算 SHA-256。
- 索引首字节相对 IB 为 `2 * firstIndex`。按磁盘顺序对 `indices` 个小端 uint16 的原始字节计算 SHA-256。每个索引减 `indexBase` 得到本记录内的顶点编号。`vbBytes`、`ibBytes` 均为模型整个缓冲区的字节数。
- 按 Blender 键块顺序写 `keyCount` 段，每段以带双引号的 UTF-8 键名和 `indexed` 或 `all dx dy dz` 开始，以单行 `end` 结束。`indexed` 行写局部编号和三分量位移，省略点取零。Blender 局部差值按 `100 × (ΔX, ΔZ, −ΔY)` 换算并舍入到 float32。同一子网格的键名唯一，不同目标可同名。

### 双键回归样本

- 原版锁甲胸甲使用 LOD 0 子网格 0 的 4,376 个顶点。`up` 沿 Blender 局部 +Z 移动 1 米，`patch` 对其中 257 个顶点施加局部位移。[锁甲样本](examples/f_body014_0000-lod0-0.mhwishape)

运行时回归将读出的位移与固定的 Blender 参考值逐点比较。参考文件按键、顶点和 XYZ 分量顺序保存游戏局部位移，每个分量为 float32。[固定参考](runtime/test/fixtures/v3/)

[C++ 读取回归](runtime/test/equipment_shape_file.cpp) 接受模型根目录和导出文件，逐分量对照同名 `.f32`。[D3D12 WARP 绘制回归](runtime/test/equipment_draws.cpp) 以 `--body 安装根目录 已安装的V3文件` 运行，核对深度及颜色绘制的双键叠加、分别归零和原始顶点恢复。

## 离线回归

在 VS x64 开发环境中，将 `$chunk` 设为包含 `pl/` 的原版游戏解包目录，`$python` 设为 Python 3 可执行文件。加上 `-Hardware` 会在显卡上额外运行七目标绘制测试。

```powershell
./runtime/test/run-offline.ps1 -Chunk $chunk -Python $python -Runtime build/equipment -Output build/equipment/offline -Hardware
```

每轮将固定样本、参考和指定的 MOD3 复制到独立输出目录，编译离线宿主与客户端，核验 ABI、基础模型匹配、穿戴、重载和 GPU 输出。D3D12 测试用夹具提供玩家身份，实际执行绘制和 stream output。已验证的可见模型绘制覆盖深度与颜色阶段。D16 投影沿用基础网格。[离线入口](runtime/test/run-offline.ps1)
