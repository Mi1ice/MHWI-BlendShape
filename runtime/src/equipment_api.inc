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
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    *status = mesh_data_status(part, mesh, key_count);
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
    const auto* preview = installed_equipment.find(equipment_catalogue(part), mesh, part);
    const auto& id = preview->data.keys[key].name;
    const auto bytes = static_cast<uint32_t>(id.size()+1);
    if (name && capacity >= bytes) std::memcpy(name,id.c_str(),bytes);
    return bytes;
} catch (...) {
    return 0;
}
int MHWI_GetEquipmentKeyWeight(uint64_t handle, uint32_t mesh, uint32_t key, float* out) try {
    std::lock_guard lock(state_mutex);
    if (!out) return 0;
    refresh_equipment();
    return equipment_weights.read(handle, mesh, key, *out);
} catch (...) {
    return 0;
}
int MHWI_SetEquipmentKeys(const MHWI_EquipmentWrite* writes, uint32_t count, uint32_t* failed_part) try {
    if (failed_part) *failed_part = MHWI_EQUIPMENT_SLOTS;
    if (!writes || !count) return MHWI_GROUP_REJECTED;
    mhwi::author::checkpoint("before weight lock");
    std::lock_guard lock(state_mutex);
    if (!runtime_ready.load()) return MHWI_GROUP_REJECTED;
    refresh_equipment();
    return equipment_weights.write_batch(writes, count, failed_part);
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
    return reload_equipment(handle, mesh);
} catch (...) {
    return MHWI_PREVIEW_REJECTED;
}
