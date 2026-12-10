#pragma once
#include "EquipmentClient.hpp"

namespace panel {
struct Preview {
    EquipmentApi api;
    uint64_t handle{};
    uint32_t ordinal{};
    std::vector<std::string> names;

    bool select(uint64_t selection, uint32_t mesh) {
        if (selection && selection == handle && mesh == ordinal) return true;
        handle = 0;
        if (!readEquipmentNames(api, selection, mesh, names)) return false;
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
