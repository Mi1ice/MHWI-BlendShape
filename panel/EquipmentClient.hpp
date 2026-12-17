#pragma once
#include <windows.h>
#include <cstring>
#include <string>
#include <vector>
#include "../runtime/include/equipment_api.h"

namespace panel {
struct EquipmentApi {
    decltype(&MHWI_GetCharacterSnapshot) snapshot{};
    decltype(&MHWI_EquipmentAt) at{};
    decltype(&MHWI_EquipmentWear) wear{};
    decltype(&MHWI_EquipmentMesh) mesh{};
    decltype(&MHWI_EquipmentMeshStatus) status{};
    decltype(&MHWI_EquipmentKeyName) name{};
    decltype(&MHWI_GetEquipmentKeyWeight) weight{};
    decltype(&MHWI_SetEquipmentKeys) write{};
    decltype(&MHWI_ReloadEquipmentPreviewChecked) reload{};

    bool connect(HMODULE module, decltype(&GetProcAddress) lookup = GetProcAddress) {
        *this = {};
        if (!module) return false;
        auto resolve = [lookup](HMODULE source, auto& function, const char* symbol) {
            auto address = lookup(source, symbol);
            static_assert(sizeof(address) == sizeof(function));
            std::memcpy(&function, &address, sizeof(function));
            return function != nullptr;
        };
        const bool complete = resolve(module, snapshot, "MHWI_GetCharacterSnapshot") &&
            resolve(module, at, "MHWI_EquipmentAt") &&
            resolve(module, wear, "MHWI_EquipmentWear") &&
            resolve(module, mesh, "MHWI_EquipmentMesh") &&
            resolve(module, status, "MHWI_EquipmentMeshStatus") &&
            resolve(module, name, "MHWI_EquipmentKeyName") &&
            resolve(module, weight, "MHWI_GetEquipmentKeyWeight") &&
            resolve(module, write, "MHWI_SetEquipmentKeys") &&
            resolve(module, reload, "MHWI_ReloadEquipmentPreviewChecked");
        if (!complete) *this = {};
        return complete;
    }
};

inline bool readEquipmentName(const EquipmentApi& api, uint64_t selection, uint32_t mesh,
                              uint32_t key, std::string& name) {
    const auto size = api.name(selection, mesh, key, nullptr, 0);
    name.resize(size);
    if (!size || api.name(selection, mesh, key, name.data(), size) != size) return false;
    name.pop_back();
    return true;
}

inline bool readEquipmentNames(const EquipmentApi& api, uint64_t selection, uint32_t mesh,
                               std::vector<std::string>& names) {
    names.clear();
    uint32_t count{};
    if (!api.mesh(selection, mesh, &count)) return false;
    for (uint32_t key = 0; key < count; ++key) {
        std::string name;
        if (!readEquipmentName(api, selection, mesh, key, name)) {
            names.clear();
            return false;
        }
        names.push_back(std::move(name));
    }
    return true;
}
}
