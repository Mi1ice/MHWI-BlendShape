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
};
std::map<DrawTarget, SampledRecord> frame_records;
const mhwi::equipment::EquippedSlotCatalogue& equipment_catalogue(unsigned part);

void replace_draw_group(DrawGroups& groups, const TargetSet& members) {
    for (auto& entry : groups)
        for (auto member : members) entry.second.erase(member);
    for (auto member : members) groups[member] = members;
}
void forget_equipment_part(unsigned part) {
    TargetSet removed;
    for (const auto& entry : requested_groups)
        if (entry.first.first == part) removed.insert(entry.first);
    for (auto target : removed) requested_groups.erase(target);
    for (auto& entry : requested_groups)
        for (auto target : removed) entry.second.erase(target);
    for (auto it = frame_records.begin(); it != frame_records.end();)
        if (it->first.first == part) it = frame_records.erase(it);
        else ++it;
}
bool draw_group_ready(const TargetSet& required, const TargetSet& available) {
    return std::includes(available.begin(), available.end(), required.begin(), required.end());
}
void sample_equipment_weights(const TargetSet& observed) {
    auto previous = std::move(frame_records);
    frame_records.clear();
    for (unsigned part = 0; part < MHWI_EQUIPMENT_SLOTS; ++part) {
        const auto& wear = equipment_catalogue(part);
        if (!wear.snapshot.player) continue;
        const auto path = mhwi::equipment::model_path(wear.snapshot);
        for (auto it = installed_equipment.previews.lower_bound({path, 0});
             it != installed_equipment.previews.end() && it->first.first == path; ++it) {
            auto& preview = it->second;
            const auto mesh = it->first.second;
            if (mesh < wear.records.size() && wear.records[mesh] == preview.data.geometry.record &&
                preview.data.slot == mhwi::equipment::part_names[part])
                frame_records.emplace(DrawTarget{part, mesh}, SampledRecord{&preview, wear.generation,
                                      preview.revision, preview.weights, preview.requested});
        }
    }
    // Publish a multi-record change only at a frame boundary, once every
    // member has a current, verified draw. Until then record the old values
    // (also at zero) to obtain evidence for subsequent frame boundaries.
    for (auto group = requested_groups.begin(); group != requested_groups.end();) {
        const auto& [target, members] = *group;
        if (members.size() <= 1 || draw_group_ready(members, observed)) {
            group = requested_groups.erase(group);
            continue;
        }
        ++group;
        auto sample = frame_records.find(target);
        if (sample != frame_records.end()) {
            auto& s = sample->second;
            const auto it = previous.find(target);
            if (it != previous.end() && it->second.wear == s.wear && it->second.revision == s.revision)
                s.weights = it->second.weights;
            else std::fill(s.weights.begin(), s.weights.end(), 0.f);
        }
    }
}
