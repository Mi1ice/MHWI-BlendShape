# 在第三方 MOD 中使用装备 C API

调用方与游戏同为 Windows x64。在插件自己的正常更新回调或工作线程中，从已加载的 `MHWI-BlendShape.dll` 用 `GetProcAddress` 按名称解析导出。找不到模块或入口时应推迟调用。SDK 的 `runtime/include/equipment_api.h` 和同目录 `equipment_slots.h` 定义 ABI，按头文件保留字段宽度、顺序和默认对齐。

| 导出名 | 输入、结果和调用时机 |
| --- | --- |
| `MHWI_EquipmentAt` | 用槽号取得 `MHWI_EquipmentInfo`。BODY=0、ARMS=1、WAIST=2、HEAD=3、LEGS=4。成功返回 1；模型可能没有可用键。读取 `generation`、`model_path` 和 `mesh_count`。 |
| `MHWI_EquipmentWear` | 输入当前选择句柄，返回此次穿戴的稳定身份；选择过期返回 0。成功重载后从新句柄查询可识别同一次穿戴。 |
| `MHWI_EquipmentMesh` | 输入选择句柄和从 0 开始的 LOD 0 序号（MOD3 记录顺序），成功时写出键数。序号可有零键。 |
| `MHWI_EquipmentMeshStatus` | 查询目标状态，区分未配置、已加载、不可读、数据无效、基准不符。查询失败时保留调用方的输出值。 |
| `MHWI_EquipmentKeyName` | 以空缓冲和容量 0 查询 UTF-8 字节数（含末尾 NUL），分配后再读；短缓冲保持原样，无效选择返回 0。 |
| `MHWI_SetEquipmentKey` | 输入句柄、网格序号、键序号和有限权重 [0,1]，成功返回 1，失败返回 0。 |
| `MHWI_GetEquipmentKeyWeight` | 成功时写出该键的手动请求权重，失败返回 0 并保留输出值。实际外观还受临时覆盖和绘制条件影响。 |
| `MHWI_SetEquipmentKeys` | 一次提交非空 `MHWI_EquipmentWrite` 数组；重复目标的同一键取最后一个值。整组返回 `MHWI_GROUP_ACCEPTED`、`MHWI_GROUP_REJECTED` 或 `MHWI_GROUP_STALE`。可传 `failed_part` 定位要重新枚举的槽，无特定槽时为 `MHWI_EQUIPMENT_SLOTS`。 |
| `MHWI_GetEquipmentMeshEvidence` | 查询实际加载的 LOD 0 网格内容证据，导出序号 21。 |
| `MHWI_SetEquipmentWeightOverride` | 替换单一控制器提交的一份临时权重覆盖，导出序号 22。 |
| `MHWI_ReloadEquipmentPreviewChecked` | 仅请求当前已加载目标。返回 `MHWI_PREVIEW_LOADED` 时，立即重新枚举该槽及键名。返回 `UNREADABLE / INVALID / BASE_MISMATCH / TOO_LARGE`（均带 `MHWI_PREVIEW_RETAINED_` 前缀）表示保留旧预览、权重和有效选择；修复后可重试。`MHWI_PREVIEW_REJECTED` 表示请求未获接受，应检查就绪状态、当前选择及目标。 |
| `MHWI_EquipmentFileError` | 从错误索引 0 逐项查询启动发现的文件错误，取得状态和 UTF-8 路径；两次调用取所需字节数和完整路径，返回 0 表示到末尾。 |

换装或成功重载使旧选择句柄失效。即使同名键保权，键顺序也可能改变。每次成功重载后重新调用 `MHWI_EquipmentAt`，按当前模型、LOD 0 序号及 UTF-8 键名重新定位；不要递增句柄、缓存旧键序号或用穿戴身份代替选择句柄。

开发版旧入口 `MHWI_SetAutomaticEquipmentKeys` 已移除，其原序号 21 现在对应不同签名的证据查询。旧开发客户端须改用下列两项具名导出。已公开的手动装备导出保留原签名和序号。 [SDK 头文件](../runtime/include/equipment_api.h) · [导出表](../runtime/equipment.def)

## 批量权重与画面生效

`MHWI_SetEquipmentKeys` 返回 `MHWI_GROUP_ACCEPTED` 后，调用方可以立即用 `MHWI_GetEquipmentKeyWeight` 读回请求值。运行时在帧边界统一采样。正常拆批绘制已通过验证；每个目标能否在这一帧显示新形态，还取决于提交绘制时的条件。

在两个胸甲与腕甲联动的离线用例中，胸甲已经按新权重绘制，后提交的腕甲在以下情况下回退到基础几何：

- 腕甲缺少配对的深度或颜色绘制。
- 录制腕甲绘制命令后，顶点缓冲被重新上传。

这两个用例中，条件恢复后的首个完整帧，两件装备都按原请求权重绘制，无需重新写入。其他故障的恢复行为，以及游戏中出现这些差异的频率、持续时间和实际影响，仍待确认。[支持范围](../README.md)

## 网格证据与临时权重覆盖

`MHWI_GetEquipmentMeshEvidence(handle, mesh, out)` 以当前选择句柄和 LOD 0 网格请求观察。保持轮询，直到可验证对应本地主角的绘制、模型骨记录范围和上传资源。成功返回 1，失败返回 0 并保留输出。证据含不透明标识、实际 MOD3 记录序号、完整顶点记录、骨记录和 Function ID 映射的字节长度与 SHA-256。每份证据关联当前穿戴、预览版本及顶点和索引资源代。改为观察另一网格会释放原覆盖。`MHWI_MeshEvidence.id` 供后续提交使用，三个 SHA-256 字段均为 32 字节原始摘要。控制器根据自己的用途核对实际内容；表情驱动还需由 Facial Expression 独立判断目标资格。证据暂缺时，手动权重接口仍可使用。

`MHWI_SetEquipmentWeightOverride(evidence, player, writes, count, accepted)` 接受一个当前网格的整份覆盖。`player` 是当前本地主角实例地址，`writes` 使用现有 `MHWI_EquipmentWrite`。每次调用替换整份集合，重复键取最后一个有效值。返回 1 表示已处理，可能有零项被接受。`accepted` 可为空；提供时必须容纳 `count` 个字节。每个字节对应一条输入，匹配当前句柄、网格、键范围且权重有限并在 [0,1] 内的项可获接受。证据过期或非零玩家地址不匹配时，调用可返回 1、全部项为 0 并释放旧覆盖。运行时在请求、录制和提交阶段复核资源身份。接受请求与实际绘制分别核验。

该接口面向单一控制器，每次请求只覆盖一个已验证网格。使用期间持续查询同一网格，并在 100 ms 内续写有效键。只轮询证据不会为权重续期。输入失效时从新批中移除相应键。传 `count = 0` 释放整份覆盖，其他参数可置零。调用失败返回 0 并释放现有覆盖。释放、到期或目标失效后，后续有效绘制使用独立的手动帧样本。覆盖期间调用手动 API 可更新和读回底值。例：底值为 0.25 时提交覆盖 0.8，若该项被接受且绘制条件成立，绘制采用 0.8，手动读回仍为 0.25。期间将底值改为 0.4，撤销后下一份就绪的手动帧样本采用 0.4。 [面板操作](../panel/README.md#自动表情)

## 最小示例：按名字调一个键

把下面函数放入现有插件的 C++17 源文件，将 SDK 的 `runtime/include` 加入包含目录，使用 UTF-8 编译。由 UI 把用户确认的模型路径、网格序号、键名和权重传入；每次调用从当前选择出发。动态解析无需导入库。

```cpp
#include <windows.h>
#include <cstring>
#include <vector>
#include "equipment_api.h"

bool set_named_key(uint32_t slot, const char* model, uint32_t mesh,
                   const char* key_name, float weight) {
    HMODULE host = GetModuleHandleW(L"MHWI-BlendShape.dll");
    if (!host || !model || !key_name) return false;
    auto at = reinterpret_cast<decltype(&MHWI_EquipmentAt)>(
        GetProcAddress(host, "MHWI_EquipmentAt"));
    auto count_keys = reinterpret_cast<decltype(&MHWI_EquipmentMesh)>(
        GetProcAddress(host, "MHWI_EquipmentMesh"));
    auto name = reinterpret_cast<decltype(&MHWI_EquipmentKeyName)>(
        GetProcAddress(host, "MHWI_EquipmentKeyName"));
    auto set = reinterpret_cast<decltype(&MHWI_SetEquipmentKey)>(
        GetProcAddress(host, "MHWI_SetEquipmentKey"));
    if (!at || !count_keys || !name || !set) return false;

    MHWI_EquipmentInfo info{};
    uint32_t count{};
    if (!at(slot, &info) || std::strcmp(info.model_path, model) != 0 ||
        mesh >= info.mesh_count || !count_keys(info.generation, mesh, &count))
        return false;

    for (uint32_t key = 0; key < count; ++key) {
        auto bytes = name(info.generation, mesh, key, nullptr, 0);
        if (!bytes) return false;
        std::vector<char> label(bytes);
        if (name(info.generation, mesh, key, label.data(), bytes) != bytes)
            return false;
        if (std::strcmp(label.data(), key_name) == 0)
            return set(info.generation, mesh, key, weight) != 0;
    }
    return false;
}
```

例如从面板对应的控制回调传入 `set_named_key(MHWI_HEAD, selected_model, selected_mesh, selected_key, 0.5f)`，确认外观后用同一选择传入 `0.0f`。模型路径取 `MHWI_EquipmentAt` 的原始 `model_path`，包括实际扩展名和分隔符；键名取当前枚举出的 UTF-8 原文。换装或调用失败时刷新选择，让用户确认当前对象再操作。

## 使用 SDK 的完整客户端源码

SDK 保留 `examples/equipment_client.cpp`、`examples/equipment_command.h` 和 `runtime/include/` 的相对位置。从 SDK 根目录的 VS x64 Developer PowerShell 可用以下命令编译调用方：

```powershell
cl /nologo /utf-8 /std:c++17 /EHsc /MT /LD examples/equipment_client.cpp /Fe:equipment_client.dll
```

在游戏启动前设置 `MHWI_EQUIPMENT_SAMPLE_DIR` 指向已存在的可写空目录，让启动的游戏继承环境变量。装入客户端后，目录中的 `client.txt` 会列出每个槽的选择句柄 H、网格 M、键序号 K 与键名。将单行命令写入同目录 `control.txt`，每次用递增序号并等到日志回执。例：`1 H M K read`、`2 H M K 0.5`、`3 H M K 0`；将 H、M、K 替换为当前十进制数字。批写可用 `4 groupn 2 H M K 0.5 H2 M2 K2 0.25`。验证后按已确认的键归零，退出游戏再移除测试客户端。
