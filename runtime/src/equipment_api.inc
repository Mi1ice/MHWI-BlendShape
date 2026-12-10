namespace {
void refresh_equipment() {
    if (!equipment_reader_ready.load()) return;
    auto read = [](mhwi::equipment::Address address, auto& value) {
        return address > 0xffff && read_value(address, value);
    };
    if (catalogue.refresh(read, reinterpret_cast<mhwi::equipment::Address>(GetModuleHandleW(nullptr)))) {
        if (weight_override.target && weight_override.target->first == MHWI_BODY) weight_override.invalidate();
        installed_equipment.begin_wear(catalogue);
        forget_equipment_part(MHWI_BODY);
        for (auto it = pending.begin(); it != pending.end();) {
            auto pair = it->second.lock();
            if (!pair || !pair->part) it = pending.erase(it);
            else ++it;
        }
        log("equipment part=0 generation=%llu path=%s records=%u lod0=%zu\n", catalogue.generation,
            catalogue.snapshot.path.data(), catalogue.snapshot.count, catalogue.records.size());
    }
    for (unsigned part = MHWI_ARMS; part < MHWI_EQUIPMENT_SLOTS; ++part) {
        auto& current = attachments[part - 1];
        if (!current.refresh(read, reinterpret_cast<mhwi::equipment::Address>(GetModuleHandleW(nullptr)), part)) continue;
        if (weight_override.target && weight_override.target->first == part) weight_override.invalidate();
        installed_equipment.begin_wear(current, part);
        forget_equipment_part(part);
        for (auto it = pending.begin(); it != pending.end();) {
            auto pair = it->second.lock();
            if (!pair || pair->part == part) it = pending.erase(it);
            else ++it;
        }
        log("equipment part=%u generation=%llu path=%s lod0=%zu\n", part, current.generation,
            current.snapshot.path.data(), current.records.size());
    }
}
const mhwi::equipment::EquippedSlotCatalogue& equipment_catalogue(unsigned part) {
    return part ? attachments[part - 1] : catalogue;
}
uint64_t equipment_selection(unsigned part) {
    const auto selection = equipment_catalogue(part).generation + installed_equipment.reloads[part];
    return selection * MHWI_EQUIPMENT_SLOTS + part;
}
int current_equipment_mesh(uint64_t handle, uint32_t mesh, uint32_t& key_count) {
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    const auto& slot = equipment_catalogue(part);
    if (!slot.snapshot.player || handle != equipment_selection(part)) return MHWI_GROUP_STALE;
    if (mesh >= slot.records.size()) return MHWI_GROUP_REJECTED;
    if (const auto* preview = installed_equipment.find(slot, mesh, part)) {
        key_count = preview->data.geometry.record == slot.records[mesh] ? static_cast<uint32_t>(preview->weights.size()) : 0;
    } else key_count = 0;
    return MHWI_GROUP_ACCEPTED;
}
bool equipment_mesh(uint64_t handle, uint32_t mesh, uint32_t& key_count) {
    refresh_equipment();
    return current_equipment_mesh(handle, mesh, key_count) == MHWI_GROUP_ACCEPTED;
}
}
int MHWI_EquipmentAt(uint32_t part, MHWI_EquipmentInfo* out) try {
    std::lock_guard lock(state_mutex);
    if (!out || part >= MHWI_EQUIPMENT_SLOTS) return 0;
    refresh_equipment();
    const auto& slot = equipment_catalogue(part);
    if (!slot.snapshot.player) return 0;
    *out = {equipment_selection(part), static_cast<uint32_t>(slot.records.size()), {}};
    const auto path = mhwi::equipment::wear_model_path(slot.snapshot);
    std::memcpy(out->model_path, path.bytes.data(), path.view().size()+1);
    return 1;
} catch (...) {
    return 0;
}
uint64_t MHWI_EquipmentWear(uint64_t handle) try {
    std::lock_guard lock(state_mutex);
    refresh_equipment();
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    const auto& slot = equipment_catalogue(part);
    return slot.snapshot.player && handle == equipment_selection(part) ?
        slot.generation * MHWI_EQUIPMENT_SLOTS + part : 0;
} catch (...) {
    return 0;
}
int MHWI_EquipmentMesh(uint64_t handle, uint32_t mesh, uint32_t* key_count) try {
    std::lock_guard lock(state_mutex);
    return key_count && equipment_mesh(handle,mesh,*key_count);
} catch (...) {
    return 0;
}
int MHWI_EquipmentMeshStatus(uint64_t handle, uint32_t mesh, uint32_t* status) try {
    std::lock_guard lock(state_mutex);
    uint32_t key_count{};
    if (!status || !equipment_mesh(handle, mesh, key_count)) return 0;
    uint32_t value = key_count ? MHWI_DATA_LOADED : MHWI_DATA_UNCONFIGURED;
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    const auto& slot = equipment_catalogue(part);
    if (!key_count) {
        if (installed_equipment.find(slot, mesh, part)) { *status = MHWI_DATA_BASE_MISMATCH; return 1; }
        const auto path = mhwi::equipment::model_path(slot.snapshot);
        value = mhwi::equipment::missing_mesh_status(file_errors, {path, mesh});
    }
    *status = value;
    return 1;
} catch (...) {
    return 0;
}
uint32_t MHWI_EquipmentFileError(uint32_t index, uint32_t* status, char* path, uint32_t capacity) try {
    if (!equipment_reader_ready.load() || !status || index >= file_errors.size()) return 0;
    const auto& error = *std::next(file_errors.begin(), index);
    *status = error.status;
    const auto size = static_cast<uint32_t>(error.path.size() + 1);
    if (path && capacity >= size) std::memcpy(path, error.path.c_str(), size);
    return size;
} catch (...) {
    return 0;
}
uint32_t MHWI_EquipmentKeyName(uint64_t handle, uint32_t mesh, uint32_t key, char* name, uint32_t capacity) try {
    std::lock_guard lock(state_mutex);
    uint32_t key_count;
    if (!equipment_mesh(handle,mesh,key_count) || key >= key_count) return 0;
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    auto* preview = installed_equipment.find(equipment_catalogue(part), mesh, part);
    const auto& id = preview->data.keys[key].name;
    const auto bytes = static_cast<uint32_t>(id.size()+1);
    if (name && capacity >= bytes) std::memcpy(name,id.c_str(),bytes);
    return bytes;
} catch (...) {
    return 0;
}
int MHWI_GetEquipmentKeyWeight(uint64_t handle, uint32_t mesh, uint32_t key, float* out) try {
    std::lock_guard lock(state_mutex);
    uint32_t key_count;
    if (!out || !equipment_mesh(handle,mesh,key_count) || key >= key_count) return 0;
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    auto* preview = installed_equipment.find(equipment_catalogue(part), mesh, part);
    *out = preview->weights[key];
    return 1;
} catch (...) {
    return 0;
}
int MHWI_SetEquipmentKeys(const MHWI_EquipmentWrite* writes, uint32_t count, uint32_t* failed_part) try {
    std::lock_guard lock(state_mutex);
    if (failed_part) *failed_part = MHWI_EQUIPMENT_SLOTS;
    if (!writes || !count || !runtime_ready.load()) return MHWI_GROUP_REJECTED;
    refresh_equipment();
    TargetSet members;
    for (uint32_t i = 0; i < count; ++i) {
        const auto& [handle, mesh, key, weight] = writes[i];
        const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
        uint32_t keys{};
        const int selection = current_equipment_mesh(handle, mesh, keys);
        if (selection != MHWI_GROUP_ACCEPTED || key >= keys ||
            !std::isfinite(weight) || weight < 0 || weight > 1) {
            if (failed_part) *failed_part = part;
            return selection == MHWI_GROUP_STALE ? MHWI_GROUP_STALE : MHWI_GROUP_REJECTED;
        }
        members.emplace(part, mesh);
    }
    auto groups = requested_groups;
    mhwi::author::checkpoint("group preparation");
    replace_draw_group(groups, members);
    requested_groups.swap(groups);
    for (uint32_t i = 0; i < count; ++i) {
        const auto& [handle, mesh, key, weight] = writes[i];
        const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
        auto* preview = installed_equipment.find(equipment_catalogue(part), mesh, part);
        preview->weights[key] = weight;
        preview->requested = true;
    }
    return MHWI_GROUP_ACCEPTED;
} catch (...) {
    return MHWI_GROUP_REJECTED;
}
int MHWI_SetEquipmentKey(uint64_t handle, uint32_t mesh, uint32_t key, float weight) try {
    const MHWI_EquipmentWrite write{handle, mesh, key, weight};
    return MHWI_SetEquipmentKeys(&write, 1, nullptr) == MHWI_GROUP_ACCEPTED;
} catch (...) {
    return 0;
}

int MHWI_GetEquipmentMeshEvidence(uint64_t handle, uint32_t mesh, MHWI_MeshEvidence* out) try {
    std::lock_guard lock(state_mutex);
    if (!out || !runtime_ready.load()) return 0;
    refresh_equipment();
    uint32_t keys{};
    if (current_equipment_mesh(handle, mesh, keys) != MHWI_GROUP_ACCEPTED || !keys) return 0;
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    auto& state = weight_override;
    state.watch({part, mesh}, GetTickCount64());
    const auto& slot = equipment_catalogue(part);
    if (!state.proof.current(frame) || state.proof.wear != slot.generation ||
        installed_equipment.find(slot, mesh, part)->revision != state.proof.revision ||
        !same_bone_range(slot.snapshot.model)) return 0;
    *out = state.proof.content;
    return 1;
} catch (...) {
    return 0;
}

int MHWI_SetEquipmentWeightOverride(uint64_t evidence, uintptr_t source_player, const MHWI_EquipmentWrite* writes,
                                    uint32_t count, uint8_t* accepted) {
    std::lock_guard lock(state_mutex);
    auto& state = weight_override;
    if (accepted) std::fill_n(accepted, count, uint8_t{});
    if (!count) { state.release(); return 1; }
    if (!writes || !source_player || !runtime_ready.load()) { state.release(); return 0; }
    try {
        refresh_equipment();
        if (!state.target || !evidence || evidence != state.proof.content.id || !state.proof.current(frame)) {
            state.release();
            return 1;
        }
        const auto [part, mesh] = *state.target;
        const auto& slot = equipment_catalogue(part);
        const auto handle = equipment_selection(part);
        uint32_t keys{};
        if (source_player != slot.snapshot.player || state.proof.wear != slot.generation ||
            current_equipment_mesh(handle, mesh, keys) != MHWI_GROUP_ACCEPTED || !keys ||
            installed_equipment.find(slot, mesh, part)->revision != state.proof.revision ||
            !same_bone_range(slot.snapshot.model)) {
            state.release();
            return 1;
        }
        state.next.clear();
        state.next.reserve((std::min)(count, keys));
        for (uint32_t i = 0; i < count; ++i) {
            const auto& write = writes[i];
            if (write.handle != handle || write.mesh != mesh || write.key >= keys ||
                !std::isfinite(write.weight) || write.weight < 0 || write.weight > 1) continue;
            const auto at = std::lower_bound(state.next.begin(), state.next.end(), write.key,
                [](const auto& entry, uint32_t key) { return entry.first < key; });
            if (at != state.next.end() && at->first == write.key) at->second = write.weight;
            else state.next.insert(at, {write.key, write.weight});
            if (accepted) accepted[i] = 1;
        }
        state.publish(GetTickCount64());
        return 1;
    } catch (...) {
        state.release();
        if (accepted) std::fill_n(accepted, count, uint8_t{});
        return 0;
    }
}

int MHWI_ReloadEquipmentPreviewChecked(uint64_t handle, uint32_t mesh) try {
    using namespace mhwi::equipment;
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    const Preview* observed{};
    // Catalogue nodes and their file paths stay stable after startup.
    mhwi::author::Charge workspace, candidate;
    std::string registered;
    Submesh target{};
    std::vector<float> weights;
    std::optional<std::map<std::string_view, size_t>> indices;
    int result = MHWI_PREVIEW_LOADED;
    try {
        {
            std::lock_guard lock(state_mutex);
            uint32_t count{};
            if (!runtime_ready.load() || !equipment_mesh(handle, mesh, count) || !count) return MHWI_PREVIEW_REJECTED;
            observed = installed_equipment.find(equipment_catalogue(part), mesh, part);
            workspace.add(observed->data.model.size()+1 + 128*1024, "reload workspace");
            registered = observed->data.model;
        }
        TargetId id{"", mesh};
        char reason[256]{};
        result = installed_equipment.read(observed->file, target, id, reason, registered, &candidate);
        if (result == MHWI_PREVIEW_LOADED) {
            workspace.add(mhwi::author::multiply(target.keys.size(), 96), "weight retention index");
            mhwi::author::checkpoint("retain weights");
            weights.resize(target.keys.size());
            indices.emplace();
            for (size_t i = 0; i < target.keys.size(); ++i) indices->emplace(target.keys[i].name, i);
        } else log_author("reload validation", observed->label.c_str(), reason);
    } catch (const mhwi::author::Limit& e) {
        log_author(e.stage, observed->label.c_str(), "budget", e.request, e.available);
        result = MHWI_PREVIEW_RETAINED_TOO_LARGE;
    } catch (const std::bad_alloc&) {
        if (!observed) return MHWI_PREVIEW_REJECTED;
        log_author("reload", observed->label.c_str(), "allocation unavailable");
        result = MHWI_PREVIEW_RETAINED_TOO_LARGE;
    }
    std::lock_guard lock(state_mutex);
    uint32_t count{};
    if (!runtime_ready.load() || !equipment_mesh(handle, mesh, count) || !count) return MHWI_PREVIEW_REJECTED;
    if (result != MHWI_PREVIEW_LOADED) return result;
    auto& preview = *installed_equipment.find(equipment_catalogue(part), mesh, part);
    if (&preview != observed || target.model != preview.data.model || target.lod0 != mesh ||
        !same_geometry(target.geometry, preview.data.geometry)) return MHWI_PREVIEW_RETAINED_BASE_MISMATCH;
    for (size_t i = 0; i < preview.weights.size(); ++i) {
        auto found = indices->find(preview.data.keys[i].name);
        if (found != indices->end()) weights[found->second] = preview.weights[i];
    }
    try {
        candidate.publish(&preview.charge);
    } catch (const mhwi::author::Limit& e) {
        log_author(e.stage, preview.label.c_str(), "budget", e.request, e.available);
        return MHWI_PREVIEW_RETAINED_TOO_LARGE;
    }
    static_assert(std::is_nothrow_swappable_v<Submesh>);
    if (weight_override.target && weight_override.target->first == part) weight_override.invalidate();
    std::swap(preview.data, target);
    preview.weights.swap(weights);
    preview.charge.swap(candidate);
    ++preview.revision;
    ++installed_equipment.reloads[part];
#ifdef MHWI_AUTHOR_TEST
    if (mhwi::author::observe_retired)
        mhwi::author::observe_retired(target.keys.size(), weights.size());
#endif
    return MHWI_PREVIEW_LOADED;
} catch (...) {
    return MHWI_PREVIEW_REJECTED;
}
