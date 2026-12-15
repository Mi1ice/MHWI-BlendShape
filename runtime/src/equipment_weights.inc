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
std::array<WearWeights, MHWI_EQUIPMENT_SLOTS> active_weights;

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
    void fill_latest(const mhwi::equipment::Submesh& previous, const MeshRequest& request) {
        for (size_t i = 0; i < previous.keys.size(); ++i) {
            const auto found = indices->find(previous.keys[i].name);
            if (found != indices->end()) values[found->second] = request.values[i];
        }
    }
    void publish(MeshRequest& request, uint64_t revision) noexcept {
        // Preserve the latest requested flag even if every key was renamed.
        static_assert(noexcept(values.swap(request.values)));
        values.swap(request.values);
        request.revision = revision;
    }
};
