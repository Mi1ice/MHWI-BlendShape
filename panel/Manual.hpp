#pragma once
#include "Configuration.hpp"
#include "Expressions.hpp"

namespace morphgui {
namespace cfg = panel::config;

inline cfg::Error groupResult(int result) {
    if (result == MHWI_GROUP_ACCEPTED) return cfg::Error::None;
    return result == MHWI_GROUP_STALE ? cfg::Error::Stale : cfg::Error::Rejected;
}

// Share the worker's per-mesh lookup with Session, including unbound
// originals that may need a new index after a same-wear reload.
struct Manual {
    const panel::EquipmentApi& api;
    std::optional<execution::Session>& session;
    bool available{true};
    const MHWI_CharacterSnapshot* snapshot{};
    const cfg::Equipment* equipment{};
    std::map<cfg::Key, cfg::Rule> bindings;
    std::map<cfg::Key, uint32_t> indices;
    std::set<uint32_t> uncertain;

    void begin(const std::optional<MHWI_CharacterSnapshot>& current) {
        snapshot = current ? &*current : nullptr;
        LARGE_INTEGER ticks{};
        QueryPerformanceCounter(&ticks);
        session->Select(snapshot, ticks.QuadPart);
    }
    void visibility(const cfg::Identity&, bool) {}

    void authorize(const cfg::Identity& id, const std::map<cfg::Key, cfg::Rule>& eligible) {
        for (const auto& [key, rule] : bindings) {
            const auto it = indices.find(key);
            const bool ambiguous = it != indices.end() && it->second == UINT32_MAX;
            std::optional<uint32_t> index;
            if (it != indices.end() && !ambiguous) index = it->second;
            session->ResolveBinding({{id.file.part, key.first, id.file.model, key.second}, rule},
                equipment->bindings.contains(key), eligible.contains(key), index,
                ambiguous || uncertain.contains(key.first));
        }
    }

    cfg::Directory resolve(const cfg::Identity& id, const cfg::Equipment& data) {
        cfg::Directory result;
        indices.clear();
        equipment = &data;
        bindings = data.bindings;
        for (const auto& e : session->Entries()) {
            const auto& target = e.binding.target;
            if (target.part != id.file.part) continue;
            cfg::Key key{target.mesh, target.name};
            bindings.try_emplace(key, e.binding.rule);
            if (e.original) result.controlled.insert(key);
        }
        if (data.manual.empty() && bindings.empty()) return result;
        const auto count = snapshot->equipment[id.file.part].mesh_count;
        std::set<uint32_t> meshes;
        for (const auto& item : data.manual) meshes.insert(item.first.first);
        for (const auto& item : bindings) meshes.insert(item.first.first);
        std::vector<std::string> names;
        for (const auto mesh : meshes) {
            if (mesh >= count) continue;
            uint32_t status{};
            if (!api.status(id.generation, mesh, &status) ||
                (status == MHWI_DATA_LOADED && !panel::readEquipmentNames(api, id.generation, mesh, names))) {
                result.uncertain.insert(mesh);
                continue;
            }
            if (status != MHWI_DATA_LOADED) {
                if (status != MHWI_DATA_UNCONFIGURED) result.uncertain.insert(mesh);
                continue;
            }
            for (uint32_t k = 0; k < names.size(); ++k) {
                cfg::Key target{mesh, names[k]};
                if (!data.manual.contains(target) && !bindings.contains(target)) continue;
                auto [it, unique] = indices.emplace(target, k);
                if (!unique) {
                    it->second = UINT32_MAX;
                    result.available.erase(target);
                } else result.available.insert(target);
            }
        }
        uncertain = result.uncertain;
        result.stale = api.wear(id.generation) != id.wear;
        return result;
    }

    cfg::Error baseline(const cfg::Identity& id, uint32_t, const std::map<cfg::Key, float>& group) const {
        if (!available) return cfg::Error::Unavailable;
        std::vector<MHWI_EquipmentWrite> writes;
        for (const auto& [key, value] : group)
            writes.push_back({id.generation, key.first, indices.at(key), value});
        return groupResult(api.write(writes.data(), static_cast<uint32_t>(writes.size()), nullptr));
    }
};
}
