#pragma once
#include <windows.h>
#include <cstring>
#include <string>
#include <vector>
#include "../runtime/include/equipment_api.h"

namespace panel {
struct EquipmentApi {
    decltype(&MHWI_EquipmentAt) at{};
    decltype(&MHWI_EquipmentMesh) mesh{};
    decltype(&MHWI_EquipmentMeshStatus) status{};
    decltype(&MHWI_EquipmentKeyName) name{};
    decltype(&MHWI_GetEquipmentKeyWeight) weight{};
    decltype(&MHWI_SetEquipmentKeys) write{};
    decltype(&MHWI_GetEquipmentMeshEvidence) evidence{};
    decltype(&MHWI_SetEquipmentWeightOverride) overrideWeights{};
    decltype(&MHWI_ReloadEquipmentPreviewChecked) reload{};

    template<class F>
    static bool resolve(HMODULE module, F& function, const char* symbol) {
        auto address = GetProcAddress(module, symbol);
        static_assert(sizeof(address) == sizeof(function));
        std::memcpy(&function, &address, sizeof(function));
        return function != nullptr;
    }

    bool connect(HMODULE module) {
        evidence = nullptr;
        overrideWeights = nullptr;
        if (module) {
            resolve(module, evidence, "MHWI_GetEquipmentMeshEvidence");
            resolve(module, overrideWeights, "MHWI_SetEquipmentWeightOverride");
        }
        return module && resolve(module, at, "MHWI_EquipmentAt") &&
            resolve(module, mesh, "MHWI_EquipmentMesh") &&
            resolve(module, status, "MHWI_EquipmentMeshStatus") &&
            resolve(module, name, "MHWI_EquipmentKeyName") &&
            resolve(module, weight, "MHWI_GetEquipmentKeyWeight") &&
            resolve(module, write, "MHWI_SetEquipmentKeys") &&
            resolve(module, reload, "MHWI_ReloadEquipmentPreviewChecked");
    }
};

inline bool readEquipmentNames(const EquipmentApi& api, uint64_t selection, uint32_t mesh,
                               std::vector<std::string>& names) {
    names.clear();
    uint32_t count{};
    if (!api.mesh(selection, mesh, &count)) return false;
    for (uint32_t key = 0; key < count; ++key) {
        const auto size = api.name(selection, mesh, key, nullptr, 0);
        std::string name(size, '\0');
        if (!size || api.name(selection, mesh, key, name.data(), size) != size) {
            names.clear();
            return false;
        }
        name.pop_back();
        names.push_back(std::move(name));
    }
    return true;
}
}
