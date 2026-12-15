namespace {
mhwi::equipment::Character current_character{};
uint64_t character_generation{};

mhwi::equipment::EquippedSlotCatalogue& mutable_slot(unsigned part) {
    return part ? attachments[part - 1] : catalogue;
}
const mhwi::equipment::EquippedSlotCatalogue& equipment_catalogue(unsigned part) {
    return mutable_slot(part);
}
void revoke_wear(unsigned part) noexcept {
    forget_equipment_part(part);
    for (auto it = pending.begin(); it != pending.end();) {
        auto pair = it->second.lock();
        if (!pair || pair->part == part) it = pending.erase(it);
        else ++it;
    }
}
void publish_wear(unsigned part, mhwi::equipment::SlotChange& next, WearWeights&& weights) noexcept {
    static_assert(std::is_nothrow_move_assignable_v<WearWeights>);
    auto& current = mutable_slot(part);
    current.publish(next);
    active_weights[part] = std::move(weights);
    log("equipment part=%u generation=%llu path=%s records=%u lod0=%zu\n", part, current.generation,
        current.snapshot.path.data(), current.snapshot.count, current.records.size());
}

void refresh_equipment() {
    using namespace mhwi::equipment;
    if (!equipment_reader_ready.load()) return;
    auto read = [](Address address, auto& value) {
        return address > 0xffff && read_value(address, value);
    };
    const auto base_address = reinterpret_cast<Address>(GetModuleHandleW(nullptr));
    const auto scene = read_scene(read, base_address);
    const bool preview = scene.policy != Policy::master;
    Players before{};
    Character target{};
    if (scene.policy != Policy::switching && discover_players(read, base_address, preview, before))
        target = select_target(scene, before);
    if (target.entry.player && !(target == current_character)) ++character_generation;

    struct Change {
        SlotChange slot;
        WearWeights weights;
        bool changed{};
    };
    std::array<Change, MHWI_EQUIPMENT_SLOTS> changes{};
    for (unsigned part = 0; part < changes.size(); ++part) {
        const auto& current = equipment_catalogue(part);
        auto& change = changes[part];
        auto& next = change.slot;
        next.snapshot = read_equipped_slot(read, base_address, target, character_generation, part);
        if (next.snapshot == current.snapshot) continue;
        change.changed = true;
        revoke_wear(part);
        if (!next.snapshot.player) continue;
        try {
            mhwi::author::checkpoint("wear records");
            if (next.read_records(read) &&
                read_equipped_slot(read, base_address, target, character_generation, part) == next.snapshot) {
                change.weights = prepare_wear(part, current.generation + 1, next);
                if (read_equipped_slot(read, base_address, target, character_generation, part) == next.snapshot)
                    continue;
            }
        } catch (const std::bad_alloc&) {
            log("equipment part=%u wear allocation unavailable\n", part);
        }
        next = {};
        change.weights = {};
    }
    // The caller holds state_mutex, but game memory can change while resolving the five slots.
    Players after{};
    if (target.entry.player && (!discover_players(read, base_address, preview, after) ||
        !(before == after) || !(scene == read_scene(read, base_address)))) target = {};
    for (unsigned part = 0; part < changes.size(); ++part) {
        auto& change = changes[part];
        const auto& current = equipment_catalogue(part);
        if (!target.entry.player) {
            if (!current.snapshot.player) continue;
            if (!change.changed) revoke_wear(part);
            change.slot = {};
            change.weights = {};
        } else if (!change.changed || (!current.snapshot.player && !change.slot.snapshot.player)) continue;
        publish_wear(part, change.slot, std::move(change.weights));
    }
    current_character = target;
}
uint64_t equipment_selection(unsigned part) {
    const auto& slot = equipment_catalogue(part);
    const auto selection = slot.generation + slot.reloads;
    return selection * MHWI_EQUIPMENT_SLOTS + part;
}
int current_equipment_mesh(uint64_t handle, uint32_t mesh, uint32_t& key_count) {
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    const auto& slot = equipment_catalogue(part);
    if (!slot.snapshot.player || handle != equipment_selection(part)) return MHWI_GROUP_STALE;
    if (mesh >= slot.records.size()) return MHWI_GROUP_REJECTED;
    if (const auto* preview = installed_equipment.find(slot, mesh, part)) {
        key_count = preview->data.geometry.record == slot.records[mesh] ? static_cast<uint32_t>(preview->data.keys.size()) : 0;
    } else key_count = 0;
    return MHWI_GROUP_ACCEPTED;
}
bool equipment_mesh(uint64_t handle, uint32_t mesh, uint32_t& key_count) {
    refresh_equipment();
    return current_equipment_mesh(handle, mesh, key_count) == MHWI_GROUP_ACCEPTED;
}
bool equipment_info(unsigned part, MHWI_EquipmentInfo& info) {
    const auto& slot = equipment_catalogue(part);
    if (!slot.snapshot.player) return false;
    info = {equipment_selection(part), static_cast<uint32_t>(slot.records.size()), {}};
    const auto path = mhwi::equipment::wear_model_path(slot.snapshot);
    std::memcpy(info.model_path, path.bytes.data(), path.view().size()+1);
    return true;
}
uint64_t equipment_wear(unsigned part) {
    return equipment_catalogue(part).generation * MHWI_EQUIPMENT_SLOTS + part;
}
}
int MHWI_GetCharacterSnapshot(MHWI_CharacterSnapshot* out) try {
    if (!out || !equipment_reader_ready.load()) return 0;
    std::lock_guard lock(state_mutex);
    refresh_equipment();
    if (!current_character.entry.player) return 0;
    MHWI_CharacterSnapshot result{};
    result.target_id = character_generation;
    result.player_address = current_character.entry.player;
    for (unsigned part = 0; part < MHWI_EQUIPMENT_SLOTS; ++part)
        if (equipment_info(part, result.equipment[part])) result.wear[part] = equipment_wear(part);
    *out = result;
    return 1;
} catch (...) {
    return 0;
}
int MHWI_EquipmentAt(uint32_t part, MHWI_EquipmentInfo* out) try {
    std::lock_guard lock(state_mutex);
    if (!out || part >= MHWI_EQUIPMENT_SLOTS) return 0;
    refresh_equipment();
    return equipment_info(part, *out);
} catch (...) {
    return 0;
}
uint64_t MHWI_EquipmentWear(uint64_t handle) try {
    std::lock_guard lock(state_mutex);
    refresh_equipment();
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    const auto& slot = equipment_catalogue(part);
    return slot.snapshot.player && handle == equipment_selection(part) ?
        equipment_wear(part) : 0;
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
    const auto* request = current_request(part, mesh, *preview);
    if (!request) return 0;
    *out = request->values[key];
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
    requested_groups.swap(groups);
    for (uint32_t i = 0; i < count; ++i) {
        const auto& [handle, mesh, key, weight] = writes[i];
        const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
        auto* preview = installed_equipment.find(equipment_catalogue(part), mesh, part);
        auto& request = *current_request(part, mesh, *preview);
        request.values[key] = weight;
        request.requested = true;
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

int MHWI_ReloadEquipmentPreviewChecked(uint64_t handle, uint32_t mesh) try {
    using namespace mhwi::equipment;
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    const Preview* observed{};
    uint64_t generation{}, revision{};
    // Catalogue nodes and their file paths stay stable after startup.
    mhwi::author::Charge workspace, candidate;
    std::string registered;
    Submesh target{};
    WeightMigration migration;
    int result = MHWI_PREVIEW_LOADED;
    try {
        {
            std::lock_guard lock(state_mutex);
            uint32_t count{};
            if (!runtime_ready.load() || !equipment_mesh(handle, mesh, count) || !count) return MHWI_PREVIEW_REJECTED;
            observed = installed_equipment.find(equipment_catalogue(part), mesh, part);
            generation = equipment_catalogue(part).generation;
            revision = observed->revision;
            workspace.add(observed->data.model.size()+1 + 128*1024, "reload workspace");
            mhwi::author::checkpoint("reload model");
            registered = observed->data.model;
        }
        TargetId id{"", mesh};
        char reason[256]{};
        result = installed_equipment.read(observed->file, target, id, reason, registered, &candidate);
        if (result == MHWI_PREVIEW_LOADED) {
            migration.prepare(target, workspace);
        } else log_author("reload validation", observed->label.c_str(), reason);
    } catch (const mhwi::author::Limit& e) {
        log_author(e.stage, observed->label.c_str(), "budget", e.request, e.available);
        result = MHWI_PREVIEW_RETAINED_TOO_LARGE;
    } catch (const std::bad_alloc&) {
        if (!observed) return MHWI_PREVIEW_REJECTED;
        log_author("reload", observed->label.c_str(), "allocation unavailable");
        result = MHWI_PREVIEW_RETAINED_TOO_LARGE;
    }
    mhwi::author::checkpoint("reload recheck");
    std::lock_guard lock(state_mutex);
    uint32_t count{};
    if (!runtime_ready.load() || !equipment_mesh(handle, mesh, count) || !count) return MHWI_PREVIEW_REJECTED;
    auto& slot = mutable_slot(part);
    auto& preview = *installed_equipment.find(slot, mesh, part);
    auto* request = current_request(part, mesh, preview);
    if (slot.generation != generation || &preview != observed || preview.revision != revision || !request)
        return MHWI_PREVIEW_REJECTED;
    if (result != MHWI_PREVIEW_LOADED) return result;
    if (target.model != preview.data.model || target.slot != preview.data.slot || target.lod0 != mesh ||
        !same_geometry(target.geometry, preview.data.geometry)) return MHWI_PREVIEW_RETAINED_BASE_MISMATCH;
    migration.fill_latest(preview.data, *request);
    const auto sample = frame_records.find({part, mesh});
    try {
        candidate.publish(&preview.charge);
    } catch (const mhwi::author::Limit& e) {
        log_author(e.stage, preview.label.c_str(), "budget", e.request, e.available);
        return MHWI_PREVIEW_RETAINED_TOO_LARGE;
    }
    // The transfer was the last fallible step. Retire both payloads after unlocking.
    installed_equipment.publish_reload(preview, target, candidate);
    migration.publish(*request, preview.revision);
    ++slot.reloads;
    if (sample != frame_records.end()) frame_records.erase(sample);
#ifdef MHWI_AUTHOR_TEST
    if (mhwi::author::observe_retired)
        mhwi::author::observe_retired(target.keys.size(), migration.values.size());
#endif
    return MHWI_PREVIEW_LOADED;
} catch (...) {
    return MHWI_PREVIEW_REJECTED;
}
