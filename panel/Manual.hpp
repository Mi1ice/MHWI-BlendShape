#pragma once
#include "Configuration.hpp"
#include "Expressions.hpp"

namespace morphgui {
namespace cfg = panel::config;

inline cfg::Error groupResult(int result) {
    if (result == MHWI_GROUP_ACCEPTED) return cfg::Error::None;
    return result == MHWI_GROUP_STALE ? cfg::Error::Stale : cfg::Error::Rejected;
}

// One discovery round. Only manual requests participate in this client.
// The existing Session remains the sole owner of live control and restoration.
struct Manual {
    const panel::EquipmentApi& api;
    const std::optional<execution::Session>& session;
    const MHWI_CharacterSnapshot* snapshot{};
    std::map<cfg::Key, uint32_t> indices;

    void begin(const std::optional<MHWI_CharacterSnapshot>& current) {
        snapshot = current ? &*current : nullptr;
    }
    void visibility(const cfg::Identity&, bool) {}
    void authorize(const cfg::Identity&, const std::map<cfg::Key, cfg::Rule>&) {}

    cfg::Directory resolve(const cfg::Identity& id, const cfg::Equipment& data) {
        cfg::Directory result;
        indices.clear();
        if (data.manual.empty()) return result;
        const auto count = snapshot->equipment[id.file.part].mesh_count;
        std::vector<std::string> names;
        uint32_t previous = UINT32_MAX;
        for (const auto& [key, value] : data.manual) {
            const auto mesh = key.first;
            if (mesh >= count || mesh == previous) continue;
            previous = mesh;
            uint32_t status{};
            if (!api.status(id.generation, mesh, &status) ||
                (status == MHWI_DATA_LOADED && !panel::readEquipmentNames(api, id.generation, mesh, names))) {
                result.uncertain.insert(mesh);
                continue;
            }
            if (status != MHWI_DATA_LOADED) continue;
            for (uint32_t k = 0; k < names.size(); ++k) {
                cfg::Key target{mesh, names[k]};
                if (!data.manual.contains(target)) continue;
                if (!indices.emplace(target, k).second) {
                    result.available.erase(target);
                    continue;
                }
                result.available.insert(target);
                if (session && session->Controls(id.wear, {id.file.part, mesh, id.file.model, names[k]}))
                    result.controlled.insert(target);
            }
        }
        result.stale = api.wear(id.generation) != id.wear;
        return result;
    }

    cfg::Error baseline(const cfg::Identity& id, uint32_t, const std::map<cfg::Key, float>& group) const {
        std::vector<MHWI_EquipmentWrite> writes;
        for (const auto& [key, value] : group)
            writes.push_back({id.generation, key.first, indices.at(key), value});
        return groupResult(api.write(writes.data(), static_cast<uint32_t>(writes.size()), nullptr));
    }
};
}
