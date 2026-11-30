#pragma once
#include "equipment_installation.h"
#include "equipped_slot.h"
#include "../include/equipment_api.h"

namespace mhwi::equipment {
inline constexpr const char* part_names[MHWI_EQUIPMENT_SLOTS] = {"body","arms","waist","head","legs"};

struct Preview {
    std::filesystem::path file;
    Submesh data;
    std::vector<float> weights;
    size_t record_draw{};
    bool requested{};
    uint64_t revision{};
};

struct InstalledEquipment {
    std::filesystem::path native, extracted;
    PackedGeometry packed;
    std::map<TargetId, Preview> previews;
    std::array<uint64_t, MHWI_EQUIPMENT_SLOTS> reloads{};

    int read(const std::filesystem::path& file, Submesh& target,
             TargetId& attributed, std::string& reason, const std::string& registered_model = {}) const {
        std::ifstream input(file);
        if (!input) return MHWI_PREVIEW_RETAINED_UNREADABLE;
        try {
            target = read_submesh(input, file, {native, &packed, &extracted}, attributed, registered_model);
            return MHWI_PREVIEW_LOADED;
        } catch (const std::filesystem::filesystem_error& e) {
            reason = e.what();
            return MHWI_PREVIEW_RETAINED_UNREADABLE;
        } catch (const std::runtime_error& e) {
            reason = e.what();
            if (input.bad() || reason.rfind("cannot ", 0) == 0) return MHWI_PREVIEW_RETAINED_UNREADABLE;
            if (reason.rfind("base_mismatch:", 0) == 0 || reason.rfind("invalid MOD3", 0) == 0)
                return MHWI_PREVIEW_RETAINED_BASE_MISMATCH;
            return MHWI_PREVIEW_RETAINED_INVALID;
        }
    }

    Preview* find(const EquippedSlotCatalogue& wear, unsigned mesh, unsigned part = MHWI_BODY) {
        if (!wear.snapshot.player || mesh >= wear.records.size()) return nullptr;
        auto it = previews.find({model_path(wear.snapshot), mesh});
        return it != previews.end() && it->second.data.slot == part_names[part] ? &it->second : nullptr;
    }
    void begin_wear(const EquippedSlotCatalogue& wear, unsigned part = MHWI_BODY) {
        if (!wear.snapshot.player) return;
        const auto path = model_path(wear.snapshot);
        for (auto it = previews.lower_bound({path, 0}); it != previews.end() && it->first.first == path; ++it)
            if (it->second.data.slot == part_names[part]) {
                std::fill(it->second.weights.begin(), it->second.weights.end(), 0.f);
                it->second.requested = false;
            }
    }
};
}
