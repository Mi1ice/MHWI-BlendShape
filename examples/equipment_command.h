#pragma once
#include "../runtime/include/equipment_api.h"
#include <iomanip>
#include <istream>
#include <ostream>
#include <string>
#include <vector>

inline constexpr const char* equipment_parts[] = {"body", "arms", "waist", "head", "legs"};
static_assert(sizeof(equipment_parts) / sizeof(*equipment_parts) == MHWI_EQUIPMENT_SLOTS);

struct EquipmentCommandApi {
    decltype(&MHWI_SetEquipmentKey) set;
    decltype(&MHWI_SetEquipmentKeys) group;
    decltype(&MHWI_GetEquipmentKeyWeight) get;
    decltype(&MHWI_ReloadEquipmentPreviewChecked) reload;
    decltype(&MHWI_EquipmentMesh) get_mesh_key_count;
    decltype(&MHWI_EquipmentKeyName) name;
    decltype(&MHWI_EquipmentWear) wear;
};

enum class NamedWriteResult { rejected, accepted, stale, not_found };

inline NamedWriteResult write_named_key(const EquipmentCommandApi& api, uint64_t handle, uint32_t mesh,
                                       const std::string& label, float value) {
    uint32_t key_count{};
    if (!api.group || !api.wear) return NamedWriteResult::rejected;
    if (!api.get_mesh_key_count(handle, mesh, &key_count)) return api.wear(handle) ? NamedWriteResult::rejected : NamedWriteResult::stale;
    for (uint32_t key = 0; key < key_count; ++key) {
        const auto size = api.name(handle, mesh, key, nullptr, 0);
        std::vector<char> bytes(size);
        if (!size || api.name(handle, mesh, key, bytes.data(), size) != size)
            return api.wear(handle) ? NamedWriteResult::rejected : NamedWriteResult::stale;
        if (label != bytes.data()) continue;
        const MHWI_EquipmentWrite write{handle, mesh, key, value};
        switch (api.group(&write, 1, nullptr)) {
        case MHWI_GROUP_ACCEPTED: return NamedWriteResult::accepted;
        case MHWI_GROUP_STALE: return NamedWriteResult::stale;
        default: return NamedWriteResult::rejected;
        }
    }
    return api.wear(handle) ? NamedWriteResult::not_found : NamedWriteResult::stale;
}

// Return true when the writer receives a successful numeric write followed by "exit".
inline bool run_equipment_command(std::istream& input, std::ostream& log, uint64_t& serial,
                                  const EquipmentCommandApi& api) {
    uint64_t sequence, selection_handle;
    uint32_t mesh, key;
    float value;
    if (!(input >> sequence) || sequence <= serial) return false;
    input >> std::ws;
    if (input.peek() == 'r') {
        std::string op;
        if (!api.reload || !(input >> op >> selection_handle >> mesh) || op != "reload") return false;
        serial = sequence;
        const auto result = api.reload(selection_handle, mesh);
        log << "reload " << serial << " generation=" << selection_handle << " mesh=" << mesh
            << " result=" << result << '\n';
        switch (result) {
        case MHWI_PREVIEW_LOADED: log << "preview loaded; re-enumerate equipment and select the key by name"; break;
        case MHWI_PREVIEW_REJECTED: log << "preview unavailable; re-enumerate equipment"; break;
        case MHWI_PREVIEW_RETAINED_INVALID: log << "invalid shape file; still previewing last successful version"; break;
        case MHWI_PREVIEW_RETAINED_UNREADABLE: log << "cannot read shape file; still previewing last successful version"; break;
        case MHWI_PREVIEW_RETAINED_BASE_MISMATCH: log << "base mesh mismatch; still previewing last successful version"; break;
        case MHWI_PREVIEW_RETAINED_TOO_LARGE: log << "capacity or memory unavailable; still previewing last successful version"; break;
        default: log << "unknown reload result"; break;
        }
        log << std::endl;
        return false;
    }
    if (input.peek() == 'g') {
        std::string operation;
        uint32_t count;
        if (!api.group || !(input >> operation >> count) || operation != "groupn" || !count) return false;
        std::vector<MHWI_EquipmentWrite> writes;
        MHWI_EquipmentWrite w{};
        while (writes.size() < count && input >> w.handle >> w.mesh >> w.key >> w.weight)
            writes.push_back(w);
        if (writes.size() != count) return false;
        serial = sequence;
        uint32_t failed{};
        const auto result = api.group(writes.data(), count, &failed);
        log << "group " << serial << " result=" << result;
        if (failed < MHWI_EQUIPMENT_SLOTS) log << " failed_part=" << equipment_parts[failed];
        log << std::endl;
        return false;
    }
    if (!(input >> selection_handle >> mesh >> std::ws)) return false;
    if (input.peek() == '"') {
        std::string label;
        if (!(input >> std::quoted(label) >> value)) return false;
        serial = sequence;
        const auto result = write_named_key(api, selection_handle, mesh, label, value);
        log << "request " << serial << " generation=" << selection_handle << " mesh=" << mesh
            << " name=" << std::quoted(label) << " weight=" << value;
        switch (result) {
        case NamedWriteResult::accepted: log << " accepted=1 result=accepted"; break;
        case NamedWriteResult::rejected: log << " accepted=0 result=rejected"; break;
        case NamedWriteResult::not_found: log << " accepted=0 result=not_found"; break;
        case NamedWriteResult::stale: log << " accepted=0 result=stale; re-enumerate equipment and select the key by name"; break;
        }
        log << std::endl;
        return false;
    }
    if (!(input >> key)) return false;
    input >> std::ws;
    if (input.peek() == 'r') {
        std::string operation;
        if (!(input >> operation) || operation != "read") return false;
        serial = sequence;
        const auto ok = api.get(selection_handle, mesh, key, &value);
        log << "read " << serial << " generation=" << selection_handle << " mesh=" << mesh
            << " key=" << key << " accepted=" << ok;
        if (ok) log << " weight=" << value;
        log << std::endl;
    } else if (input >> value) {
        serial = sequence;
        const auto ok = api.set(selection_handle, mesh, key, value);
        log << "request " << serial << " generation=" << selection_handle << " mesh=" << mesh
            << " key=" << key << " weight=" << value << " accepted=" << ok << std::endl;
        std::string after;
        if (ok && input >> after && after == "exit") {
            log << "writer finished" << std::endl;
            return true;
        }
    }
    return false;
}
