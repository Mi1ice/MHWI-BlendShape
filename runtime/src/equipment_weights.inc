// Requests belong to the current wear only. All access is under state_mutex
// except for construction of the private reload candidate.
struct MeshRequest {
    unsigned mesh;
    uint64_t revision;
    std::vector<float> values;
    bool requested;
};
struct WearWeights {
    uint64_t generation{};
    std::vector<MeshRequest> requests;
};

WearWeights prepare_wear(unsigned part, uint64_t generation, const mhwi::equipment::SlotChange& slot) {
    using namespace mhwi::equipment;
    WearWeights next{generation, {}};
    const auto path = wear_model_path(slot.snapshot);
    const auto& all = installed_equipment.previews;
    auto first = all.lower_bound(TargetView{path.view(), 0});
    auto last = first;
    auto matches = [&](const auto& entry) {
        const auto mesh = entry.first.second;
        const auto& data = entry.second.data;
        return mesh < slot.records.size() && slot.records[mesh] == data.geometry.record &&
               data.slot == part_names[part];
    };
    size_t count = 0;
    while (last != all.end() && last->first.first == path.view()) {
        if (matches(*last)) ++count;
        ++last;
    }
    next.requests.reserve(count);
    for (; first != last; ++first) {
        if (!matches(*first)) continue;
        const auto& preview = first->second;
        mhwi::author::checkpoint("wear values");
        next.requests.push_back({first->first.second, preview.revision,
                                 std::vector<float>(preview.data.keys.size()), false});
    }
    return next;
}

using DrawGroups = std::map<DrawTarget, TargetSet>;
struct SampledRecord {
    uint64_t wear, revision;
    std::vector<float> weights;
    bool requested;
    unsigned index_count;
};
using FrameRecords = std::map<DrawTarget, SampledRecord>;

// Borrow only within the final reload lock. The lock-free candidate owns no live references.
struct MigrationTarget {
    MeshRequest& request;
    FrameRecords::iterator sample;
};

struct WeightMigration {
    std::vector<float> values;
    std::optional<std::map<std::string_view, size_t>> indices;

    void prepare(const mhwi::equipment::Submesh& target, mhwi::author::Charge& workspace) {
        workspace.add(mhwi::author::multiply(target.keys.size(), 96), "weight retention index");
        mhwi::author::checkpoint("retain weights");
        values.resize(target.keys.size());
        indices.emplace();
        mhwi::author::checkpoint("migration index");
        for (size_t i = 0; i < target.keys.size(); ++i) indices->emplace(target.keys[i].name, i);
    }
    void fill_latest(const mhwi::equipment::Submesh& previous, const MigrationTarget& destination) {
        for (size_t i = 0; i < previous.keys.size(); ++i) {
            const auto found = indices->find(previous.keys[i].name);
            if (found != indices->end()) values[found->second] = destination.request.values[i];
        }
    }
};

class EquipmentWeights {
    std::array<WearWeights, MHWI_EQUIPMENT_SLOTS> active_weights;
    DrawGroups requested_groups;
    FrameRecords frame_records;
    uint64_t frame_number{};

    MeshRequest* current_request(unsigned part, unsigned mesh, const mhwi::equipment::Preview& preview) noexcept {
        auto& active = active_weights[part];
        if (active.generation != equipment_catalogue(part).generation) return nullptr;
        auto& entries = active.requests;
        auto it = std::lower_bound(entries.begin(), entries.end(), mesh,
            [](const MeshRequest& item, unsigned key) { return item.mesh < key; });
        if (it == entries.end() || it->mesh != mesh || it->revision != preview.revision ||
            it->values.size() != preview.data.keys.size()) return nullptr;
        return &*it;
    }

    void replace_draw_group(DrawGroups& groups, const TargetSet& members) {
        for (auto& entry : groups)
            for (auto member : members) entry.second.erase(member);
        for (auto member : members) groups[member] = members;
    }
    bool draw_group_ready(const TargetSet& required, const TargetSet& available) {
        return std::includes(available.begin(), available.end(), required.begin(), required.end());
    }

public:
    void publish_wear(unsigned part, WearWeights&& weights) noexcept {
        static_assert(std::is_nothrow_move_assignable_v<WearWeights>);
        active_weights[part] = std::move(weights);
    }
    void revoke(unsigned part) noexcept {
        active_weights[part] = {};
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

    bool read(uint64_t handle, unsigned mesh, unsigned key, float& value) {
        uint32_t keys{};
        if (current_equipment_mesh(handle, mesh, keys) != MHWI_GROUP_ACCEPTED || key >= keys) return false;
        const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
        const auto* preview = installed_equipment.find(equipment_catalogue(part), mesh, part);
        const auto* request = current_request(part, mesh, *preview);
        if (!request) return false;
        value = request->values[key];
        return true;
    }

    int write_batch(const MHWI_EquipmentWrite* writes, uint32_t count, uint32_t* failed_part) {
        TargetSet members;
        for (uint32_t i = 0; i < count; ++i) {
            const auto& [handle, mesh, key, weight] = writes[i];
            const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
            uint32_t keys{};
            const int selection = current_equipment_mesh(handle, mesh, keys);
            if (selection != MHWI_GROUP_ACCEPTED || key >= keys ||
                !current_request(part, mesh, *installed_equipment.find(equipment_catalogue(part), mesh, part)) ||
                !std::isfinite(weight) || weight < 0 || weight > 1) {
                if (failed_part) *failed_part = part;
                return selection == MHWI_GROUP_STALE ? MHWI_GROUP_STALE : MHWI_GROUP_REJECTED;
            }
            members.emplace(part, mesh);
        }
        auto groups = requested_groups;
        mhwi::author::checkpoint("group preparation");
        replace_draw_group(groups, members);
        static_assert(noexcept(requested_groups.swap(groups)));
        requested_groups.swap(groups);
        for (uint32_t i = 0; i < count; ++i) {
            const auto& [handle, mesh, key, weight] = writes[i];
            const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
            const auto* preview = installed_equipment.find(equipment_catalogue(part), mesh, part);
            auto& request = *current_request(part, mesh, *preview);
            request.values[key] = weight;
            request.requested = true;
        }
        return MHWI_GROUP_ACCEPTED;
    }

    std::optional<MigrationTarget> migration_target(unsigned part, unsigned mesh,
                                                     const mhwi::equipment::Preview& preview) {
        auto* request = current_request(part, mesh, preview);
        if (!request) return std::nullopt;
        return MigrationTarget{*request, frame_records.find({part, mesh})};
    }
    void publish_migration(const MigrationTarget& destination, WeightMigration& migration, uint64_t revision) noexcept {
        // Preserve the latest requested flag even if every key was renamed.
        auto& request = destination.request;
        static_assert(noexcept(migration.values.swap(request.values)));
        migration.values.swap(request.values);
        request.revision = revision;
        if (destination.sample != frame_records.end()) frame_records.erase(destination.sample);
    }

    // Borrow only under state_mutex. Discarding a failed frame also breaks adjacent-frame reuse.
    const FrameRecords* samples(uint64_t number) const noexcept {
        return number == frame_number ? &frame_records : nullptr;
    }
    bool is_current(uint64_t number, DrawTarget target, uint64_t wear, uint64_t revision) const {
        if (number != frame_number) return false;
        const auto it = frame_records.find(target);
        return it != frame_records.end() && it->second.wear == wear && it->second.revision == revision;
    }
    void discard_frame() noexcept { frame_records.clear(); }

    void sample(uint64_t number, const TargetSet& observed) {
        FrameRecords next;
        for (unsigned part = 0; part < active_weights.size(); ++part) {
            const auto& active = active_weights[part];
            for (const auto& request : active.requests) {
                const DrawTarget target{part, request.mesh};
                const auto* preview = current_resource(target, active.generation, request.revision, request.values.size());
                if (!preview) continue;
                next.emplace(target, SampledRecord{active.generation, request.revision, request.values,
                                                   request.requested, preview->data.geometry.indices});
            }
        }
        // Publish a multi-record change only at a frame boundary, once every
        // member has a current, verified draw. Until then record the old values
        // (also at zero) to obtain evidence for subsequent frame boundaries.
        for (const auto& [target, members] : requested_groups) {
            if (members.size() <= 1 || draw_group_ready(members, observed)) continue;
            auto entry = next.find(target);
            if (entry != next.end()) {
                auto& s = entry->second;
                const auto it = frame_records.find(target);
                if (number == frame_number + 1 && it != frame_records.end() &&
                    it->second.wear == s.wear && it->second.revision == s.revision)
                    s.weights = it->second.weights;
                else std::fill(s.weights.begin(), s.weights.end(), 0.f);
            }
        }
        static_assert(noexcept(frame_records.swap(next)));
        frame_records.swap(next);
        frame_number = number;
        for (auto it = requested_groups.begin(); it != requested_groups.end();) {
            if (it->second.size() <= 1 || draw_group_ready(it->second, observed)) it = requested_groups.erase(it);
            else ++it;
        }
    }

    const auto& wears() const noexcept { return active_weights; }
    const auto& groups() const noexcept { return requested_groups; }
};
EquipmentWeights equipment_weights;
