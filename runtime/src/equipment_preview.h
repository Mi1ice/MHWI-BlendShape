#pragma once
#include "equipment_installation.h"
#include "equipped_slot.h"
#include "../include/equipment_api.h"

namespace mhwi::equipment {
inline constexpr const char* part_names[MHWI_EQUIPMENT_SLOTS] = {"body","arms","waist","head","legs"};

struct Preview {
    author::Charge registration, charge;
    std::filesystem::path file;
    std::string label;
    Submesh data;
    size_t record_draw{};
    uint64_t revision{};

    bool matches_reload(const Submesh& target, unsigned mesh) const {
        return target.model == data.model && target.slot == data.slot && target.lod0 == mesh &&
               same_geometry(target.geometry, data.geometry);
    }
};

using TargetView = std::pair<std::string_view, unsigned>;
struct TargetOrder {
    using is_transparent = void;
    bool operator()(TargetView left, TargetView right) const noexcept { return left < right; }
};
struct InstalledEquipment {
    std::filesystem::path native, extracted;
    PackedGeometry packed;
    std::map<TargetId, Preview, TargetOrder> previews;

    int read(const std::filesystem::path& file, Submesh& target,
             TargetId& attributed, char (&reason)[256], const std::string& registered_model = {},
             author::Charge* payload = nullptr) const {
        std::ifstream input;
        try {
            input = open_shape(file);
            if (!input) return MHWI_PREVIEW_RETAINED_UNREADABLE;
            auto index = read_directory_index(input);
            const ModelSource source{native, &packed, &extracted};
            const auto model = shape_model(file, source);
            if (!registered_model.empty() && registered_model != model) return MHWI_PREVIEW_RETAINED_BASE_MISMATCH;
            attributed.first = model;
            target = read_block(input, index.target(attributed.second), source, model, payload);
            return MHWI_PREVIEW_LOADED;
        } catch (const std::filesystem::filesystem_error& e) {
            mhwi::copy_utf8_prefix(reason,e.what());
            return MHWI_PREVIEW_RETAINED_UNREADABLE;
        } catch (const std::runtime_error& e) {
            author::checkpoint("reload diagnostic");
            const std::string_view message = e.what();
            mhwi::copy_utf8_prefix(reason,message);
            if (input.bad() || message.rfind("cannot ", 0) == 0) return MHWI_PREVIEW_RETAINED_UNREADABLE;
            if (message.rfind("base_mismatch:", 0) == 0 || message.rfind("invalid MOD3", 0) == 0)
                return MHWI_PREVIEW_RETAINED_BASE_MISMATCH;
            return MHWI_PREVIEW_RETAINED_INVALID;
        }
    }

    Preview* find(const EquippedSlotCatalogue& wear, unsigned mesh, unsigned part = MHWI_BODY) {
        if (!wear.snapshot.player || mesh >= wear.records.size()) return nullptr;
        auto it = previews.find(TargetView{wear_model_path(wear.snapshot).view(), mesh});
        return it != previews.end() && it->second.data.slot == part_names[part] ? &it->second : nullptr;
    }
    void publish_reload(Preview& preview, Submesh& target, author::Charge& candidate) noexcept {
        static_assert(std::is_nothrow_swappable_v<Submesh>);
        std::swap(preview.data, target);
        preview.charge.swap(candidate);
        ++preview.revision;
    }
};
}
