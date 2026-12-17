# 在第三方 MOD 中使用装备 C API

本文描述当前开发分支。装备接口沿用 `v0.1.0-alpha` 的导出名称、序号与签名。

调用方与游戏同为 Windows x64。在插件自己的正常更新回调或工作线程中，从已加载的 `MHWI-BlendShape.dll` 用 `GetProcAddress` 按名称解析导出。找不到模块或入口时应推迟调用。SDK 的 `runtime/include/equipment_api.h` 和同目录 `equipment_slots.h` 定义 ABI，按头文件保留字段宽度、顺序和默认对齐。

| 导出名 | 输入、结果和调用时机 |
| --- | --- |
| `MHWI_GetCharacterSnapshot` | 新增 @23。传入 `MHWI_CharacterSnapshot*`，成功返回 1，复制同一次刷新中的目标身份、五槽信息及穿戴。无目标、未就绪或失败返回 0，输出不变。 |
| `MHWI_EquipmentAt` | 用槽号取得 `MHWI_EquipmentInfo`。BODY=0、ARMS=1、WAIST=2、HEAD=3、LEGS=4。成功返回 1；模型可能没有可用键。读取 `generation`、`model_path` 和 `mesh_count`。 |
| `MHWI_EquipmentWear` | 输入当前选择句柄，返回此次穿戴的稳定身份；选择过期返回 0。成功重载后从新句柄查询可识别同一次穿戴。 |
| `MHWI_EquipmentMesh` | 输入选择句柄和从 0 开始的 LOD 0 序号（MOD3 记录顺序），成功时写出键数。序号可有零键。 |
| `MHWI_EquipmentMeshStatus` | 查询目标状态，区分未配置、已加载、不可读、数据无效、基准不符。查询失败时保留调用方的输出值。 |
| `MHWI_EquipmentKeyName` | 以空缓冲和容量 0 查询 UTF-8 字节数（含末尾 NUL），分配后再读；短缓冲保持原样，无效选择返回 0。 |
| `MHWI_SetEquipmentKey` | 输入句柄、网格序号、键序号和有限权重 [0,1]，成功返回 1，失败返回 0。 |
| `MHWI_GetEquipmentKeyWeight` | 成功时写出该键当前的请求权重，失败返回 0 并保留输出值。实际外观取决于帧采样与绘制条件。 |
| `MHWI_SetEquipmentKeys` | 一次提交非空 `MHWI_EquipmentWrite` 数组；重复目标的同一键取最后一个值。整组返回 `MHWI_GROUP_ACCEPTED`、`MHWI_GROUP_REJECTED` 或 `MHWI_GROUP_STALE`。可传 `failed_part` 定位要重新枚举的槽，无特定槽时为 `MHWI_EQUIPMENT_SLOTS`。 |
| `MHWI_ReloadEquipmentPreviewChecked` | 仅请求当前已加载目标。返回 `MHWI_PREVIEW_LOADED` 时，立即重新枚举该槽及键名。返回 `UNREADABLE / INVALID / BASE_MISMATCH / TOO_LARGE`（均带 `MHWI_PREVIEW_RETAINED_` 前缀）表示保留旧预览、权重和有效选择；修复后可重试。`MHWI_PREVIEW_REJECTED` 表示请求未获接受，应检查就绪状态、当前选择及目标。 |
| `MHWI_EquipmentFileError` | 从错误索引 0 逐项查询启动发现的文件错误，取得状态和 UTF-8 路径；两次调用取所需字节数和完整路径，返回 0 表示到末尾。 |

区域栈顶为 `aTitle` 时，每轮从 sPlayer 的全部登记中选择唯一开启 Draw 的有效预览角色。无候选或有歧义时无目标。菜单变化本身不改变 `target_id`，离开菜单后仍有效的同一预览可继续受控，直至失效、换人或退出标题场景。其他场景及未识别场景沿用原生 MasterPlayer 首个登记匹配，允许成功读取的零值参与匹配。首个匹配无效时不继续查找。装备接口跟随当前目标。

`target_id` 为本进程本次连续选择的非零代号。撤销后重新选中、换角色或登记改变会产生新代号，即使地址或装备相同也要丢弃旧控制状态。`player_address` 仅供同进程保护性读取，快照不延长对象寿命。调用失败应停用旧快照。有效角色可以没有可用装备，缺失槽的 `equipment[i]` 和 `wear[i]` 均置零。用同份快照的选择句柄查询目录和写入，收到过期结果时丢弃本次计算，禁止移到另一目标重试。旧版本缺少本导出时，仍可独立调用原有装备接口。

目标代号变化会使旧穿戴及选择句柄失效。新穿戴从零权重开始。同一角色在线转离线时登记可能发生变化，客户端不得向新穿戴写回旧原值。

换装或成功重载使旧选择句柄失效。即使同名键保权，键顺序也可能改变。每次成功重载后重新调用 `MHWI_EquipmentAt`，按当前模型、LOD 0 序号及 UTF-8 键名重新定位；不要递增句柄、缓存旧键序号或用穿戴身份代替选择句柄。

请求权重由各客户端共用。需要结束控制后恢复原权重的调用方，在接管前读回请求值，结束时以当前有效句柄写回。 [SDK 头文件](../runtime/include/equipment_api.h)

## 批量权重与画面生效

`MHWI_SetEquipmentKeys` 返回 `MHWI_GROUP_ACCEPTED` 后，调用方可以立即用 `MHWI_GetEquipmentKeyWeight` 读回请求值。运行时在帧边界统一采样。正常拆批绘制已通过验证；每个目标能否在这一帧显示新形态，还取决于提交绘制时的条件。

在两个胸甲与腕甲联动的离线用例中，胸甲已经按新权重绘制，后提交的腕甲在以下情况下回退到基础几何：

- 腕甲缺少配对的深度或颜色绘制。
- 录制腕甲绘制命令后，顶点缓冲被重新上传。

这两个用例中，条件恢复后的首个完整帧，两件装备都按原请求权重绘制，无需重新写入。其他故障的恢复行为，以及游戏中出现这些差异的频率、持续时间和实际影响，仍待确认。[支持范围](../README.md)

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
