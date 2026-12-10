mhwi::equipment::InstalledEquipment installed_equipment;
std::array<mhwi::equipment::EquippedSlotCatalogue, MHWI_EQUIPMENT_SLOTS - 1> attachments;

// Protected by state_mutex. Draw recording reads this immutable frame sample.
using DrawTarget = std::pair<unsigned, unsigned>; // part, LOD 0 ordinal
using TargetSet = std::set<DrawTarget>;
using DrawGroups = std::map<DrawTarget, TargetSet>;
DrawGroups requested_groups{};
struct SampledRecord {
    mhwi::equipment::Preview* preview;
    uint64_t wear, revision;
    std::vector<float> weights;
    bool requested;
    uint64_t override_epoch{};
};
// Group fallback may only copy manual samples. Temporary overrides live separately.
std::map<DrawTarget, SampledRecord> frame_records;
const mhwi::equipment::EquippedSlotCatalogue& equipment_catalogue(unsigned part);

void replace_draw_group(DrawGroups& groups, const TargetSet& members) {
    for (auto& entry : groups)
        for (auto member : members) entry.second.erase(member);
    for (auto member : members) groups[member] = members;
}
void forget_equipment_part(unsigned part) {
    for (auto it = requested_groups.begin(); it != requested_groups.end();) {
        if (it->first.first == part) it = requested_groups.erase(it);
        else {
            auto& members = it->second;
            members.erase(members.lower_bound({part,0}), members.lower_bound({part+1,0}));
            ++it;
        }
    }
    for (auto it = frame_records.begin(); it != frame_records.end();)
        if (it->first.first == part) it = frame_records.erase(it);
        else ++it;
}
bool draw_group_ready(const TargetSet& required, const TargetSet& available) {
    return std::includes(available.begin(), available.end(), required.begin(), required.end());
}
void sample_equipment_weights(const TargetSet& observed) {
    decltype(frame_records) next;
    for (unsigned part = 0; part < MHWI_EQUIPMENT_SLOTS; ++part) {
        const auto& wear = equipment_catalogue(part);
        if (!wear.snapshot.player) continue;
        const auto normalized = mhwi::equipment::wear_model_path(wear.snapshot);
        const auto path = normalized.view();
        for (auto it = installed_equipment.previews.lower_bound(mhwi::equipment::TargetView{path, 0});
             it != installed_equipment.previews.end() && it->first.first == path; ++it) {
            auto& preview = it->second;
            const auto mesh = it->first.second;
            if (mesh < wear.records.size() && wear.records[mesh] == preview.data.geometry.record &&
                preview.data.slot == mhwi::equipment::part_names[part])
                next.emplace(DrawTarget{part, mesh}, SampledRecord{&preview, wear.generation,
                                      preview.revision, preview.weights, preview.requested});
        }
    }
    // Publish a multi-record change only at a frame boundary, once every
    // member has a current, verified draw. Until then record the old values
    // (also at zero) to obtain evidence for subsequent frame boundaries.
    for (const auto& [target, members] : requested_groups) {
        if (members.size() <= 1 || draw_group_ready(members, observed)) continue;
        auto sample = next.find(target);
        if (sample != next.end()) {
            auto& s = sample->second;
            const auto it = frame_records.find(target);
            if (it != frame_records.end() && it->second.wear == s.wear && it->second.revision == s.revision)
                s.weights = it->second.weights;
            else std::fill(s.weights.begin(), s.weights.end(), 0.f);
        }
    }
    frame_records.swap(next);
    for (auto it = requested_groups.begin(); it != requested_groups.end();) {
        if (it->second.size() <= 1 || draw_group_ready(it->second, observed)) it = requested_groups.erase(it);
        else ++it;
    }
}
