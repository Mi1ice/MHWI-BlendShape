#pragma once
#include "EquipmentClient.hpp"
#include <unordered_map>

namespace panel {
inline constexpr uint32_t allMeshes = UINT32_MAX;

struct Preview {
    struct Member { uint32_t mesh, key; bool operator==(const Member&) const = default; };
    struct Key {
        std::string name;
        std::vector<Member> members;
        bool operator==(const Key&) const = default;

        bool unique() const {
            for (size_t i = 1; i < members.size(); ++i)
                if (members[i - 1].mesh == members[i].mesh) return false;
            return !members.empty();
        }
    };

    EquipmentApi api;
    uint64_t handle{};
    uint32_t ordinal{};
    std::vector<Key> keys;
    std::unordered_map<std::string, uint32_t> byName;

    bool select(const MHWI_EquipmentInfo& info, uint32_t mesh) {
        if (info.generation && info.generation == handle && mesh == ordinal) return true;
        handle = 0;
        keys.clear();
        byName.clear();
        std::vector<std::string> names;
        const auto end = mesh == allMeshes ? info.mesh_count : mesh + 1;
        for (uint32_t m = mesh == allMeshes ? 0 : mesh; m < end; ++m) {
            if (!readEquipmentNames(api, info.generation, m, names)) return false;
            for (uint32_t k = 0; k < names.size(); ++k) {
                const auto [it, added] = byName.try_emplace(names[k], static_cast<uint32_t>(keys.size()));
                if (added) keys.push_back({std::move(names[k]), {}});
                keys[it->second].members.push_back({m, k});
            }
        }
        handle = info.generation;
        ordinal = mesh;
        return true;
    }

    bool read(uint32_t index, float& value, bool* mixed = nullptr) const {
        const auto& members = keys[index].members;
        if (!api.weight(handle, members.front().mesh, members.front().key, &value)) return false;
        if (mixed) *mixed = false;
        for (size_t i = 1; i < members.size(); ++i) {
            float other{};
            if (!api.weight(handle, members[i].mesh, members[i].key, &other)) return false;
            if (mixed && other != value) *mixed = true;
        }
        return true;
    }

    int set(uint32_t index, float value) const {
        std::vector<MHWI_EquipmentWrite> writes;
        writes.reserve(keys[index].members.size());
        for (const auto& member : keys[index].members)
            writes.push_back({handle, member.mesh, member.key, value});
        return api.write(writes.data(), static_cast<uint32_t>(writes.size()), nullptr);
    }

    int reload() const { return api.reload(handle, ordinal); }
};
}
