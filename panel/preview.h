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
    decltype(&MHWI_SetAutomaticEquipmentKeys) automatic{};
    decltype(&MHWI_ReloadEquipmentPreviewChecked) reload{};

    template<class F>
    static bool resolve(HMODULE module, F& function, const char* symbol) {
        auto address = GetProcAddress(module, symbol);
        static_assert(sizeof(address) == sizeof(function));
        std::memcpy(&function, &address, sizeof(function));
        return function != nullptr;
    }

    bool connect(HMODULE module) {
        automatic = nullptr;
        if (module) resolve(module, automatic, "MHWI_SetAutomaticEquipmentKeys");
        return module && resolve(module, at, "MHWI_EquipmentAt") &&
            resolve(module, mesh, "MHWI_EquipmentMesh") &&
            resolve(module, status, "MHWI_EquipmentMeshStatus") &&
            resolve(module, name, "MHWI_EquipmentKeyName") &&
            resolve(module, weight, "MHWI_GetEquipmentKeyWeight") &&
            resolve(module, write, "MHWI_SetEquipmentKeys") &&
            resolve(module, reload, "MHWI_ReloadEquipmentPreviewChecked");
    }
};

struct Preview {
    EquipmentApi api;
    uint64_t handle{};
    uint32_t ordinal{};
    std::vector<std::string> names;

    bool select(uint64_t selection, uint32_t mesh) {
        if (selection && selection == handle && mesh == ordinal) return true;
        handle = 0;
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
        handle = selection;
        ordinal = mesh;
        return true;
    }

    bool read(uint32_t key, float& value) const {
        return api.weight(handle, ordinal, key, &value) != 0;
    }

    int set(uint32_t key, float value) const {
        const MHWI_EquipmentWrite request{handle, ordinal, key, value};
        return api.write(&request, 1, nullptr);
    }

    int reload() const { return api.reload(handle, ordinal); }
};
}
