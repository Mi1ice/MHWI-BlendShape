namespace {
void refresh_equipment() {
    if (!equipment_reader_ready.load()) return;
    auto read = [](mhwi::equipment::Address address, auto& value) {
        return address > 0xffff && read_value(address, value);
    };
    if (catalogue.refresh(read, reinterpret_cast<mhwi::equipment::Address>(GetModuleHandleW(nullptr)))) {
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
int MHWI_EquipmentAt(uint32_t part, MHWI_EquipmentInfo* out) {
    std::lock_guard lock(state_mutex);
    if (!out || part >= MHWI_EQUIPMENT_SLOTS) return 0;
    refresh_equipment();
    const auto& slot = equipment_catalogue(part);
    if (!slot.snapshot.player) return 0;
    *out = {equipment_selection(part), static_cast<uint32_t>(slot.records.size()), {}};
    const auto path = mhwi::equipment::model_path(slot.snapshot);
    std::memcpy(out->model_path,path.c_str(),path.size()+1);
    return 1;
}
uint64_t MHWI_EquipmentWear(uint64_t handle) {
    std::lock_guard lock(state_mutex);
    refresh_equipment();
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    const auto& slot = equipment_catalogue(part);
    return slot.snapshot.player && handle == equipment_selection(part) ?
        slot.generation * MHWI_EQUIPMENT_SLOTS + part : 0;
}
int MHWI_EquipmentMesh(uint64_t handle, uint32_t mesh, uint32_t* key_count) {
    std::lock_guard lock(state_mutex);
    return key_count && equipment_mesh(handle,mesh,*key_count);
}
int MHWI_EquipmentMeshStatus(uint64_t handle, uint32_t mesh, uint32_t* status) {
    std::lock_guard lock(state_mutex);
    uint32_t key_count{};
    if (!status || !equipment_mesh(handle, mesh, key_count)) return 0;
    *status = key_count ? MHWI_DATA_LOADED : MHWI_DATA_UNCONFIGURED;
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    const auto& slot = equipment_catalogue(part);
    if (!key_count) {
        if (installed_equipment.find(slot, mesh, part)) { *status = MHWI_DATA_BASE_MISMATCH; return 1; }
        const auto path = mhwi::equipment::model_path(slot.snapshot);
        *status = mhwi::equipment::missing_mesh_status(file_errors, {path, mesh});
    }
    return 1;
}
uint32_t MHWI_EquipmentFileError(uint32_t index, uint32_t* status, char* path, uint32_t capacity) {
    if (!equipment_reader_ready.load() || !status || index >= file_errors.size()) return 0;
    const auto& error = file_errors[index];
    *status = error.status;
    const auto size = static_cast<uint32_t>(error.path.size() + 1);
    if (path && capacity >= size) std::memcpy(path, error.path.c_str(), size);
    return size;
}
uint32_t MHWI_EquipmentKeyName(uint64_t handle, uint32_t mesh, uint32_t key, char* name, uint32_t capacity) {
    std::lock_guard lock(state_mutex);
    uint32_t key_count;
    if (!equipment_mesh(handle,mesh,key_count) || key >= key_count) return 0;
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    auto* preview = installed_equipment.find(equipment_catalogue(part), mesh, part);
    const auto& id = preview->data.keys[key].name;
    const auto bytes = static_cast<uint32_t>(id.size()+1);
    if (name && capacity >= bytes) std::memcpy(name,id.c_str(),bytes);
    return bytes;
}
int MHWI_GetEquipmentKeyWeight(uint64_t handle, uint32_t mesh, uint32_t key, float* out) {
    std::lock_guard lock(state_mutex);
    uint32_t key_count;
    if (!out || !equipment_mesh(handle,mesh,key_count) || key >= key_count) return 0;
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    auto* preview = installed_equipment.find(equipment_catalogue(part), mesh, part);
    *out = preview->weights[key];
    return 1;
}
int MHWI_SetEquipmentKeys(const MHWI_EquipmentWrite* writes, uint32_t count, uint32_t* failed_part) {
    std::lock_guard lock(state_mutex);
    if (failed_part) *failed_part = MHWI_EQUIPMENT_SLOTS;
    if (!writes || !count || !runtime_ready.load()) return MHWI_GROUP_REJECTED;
    refresh_equipment();
#ifdef MHWI_RENDER_CANDIDATE
    if(!route::accepting())return MHWI_GROUP_REJECTED;
#endif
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
    replace_draw_group(requested_groups, members);
    for (uint32_t i = 0; i < count; ++i) {
        const auto& [handle, mesh, key, weight] = writes[i];
        const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
        auto* preview = installed_equipment.find(equipment_catalogue(part), mesh, part);
        preview->weights[key] = weight;
        preview->requested = true;
    }
    return MHWI_GROUP_ACCEPTED;
}
int MHWI_SetEquipmentKey(uint64_t handle, uint32_t mesh, uint32_t key, float weight) {
    const MHWI_EquipmentWrite write{handle, mesh, key, weight};
    return MHWI_SetEquipmentKeys(&write, 1, nullptr) == MHWI_GROUP_ACCEPTED;
}

int MHWI_ReloadEquipmentPreviewChecked(uint64_t handle, uint32_t mesh) {
    using namespace mhwi::equipment;
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    std::filesystem::path file;
    std::string registered_model;
    {
        std::lock_guard lock(state_mutex);
        uint32_t count{};
        if (!runtime_ready.load() || !equipment_mesh(handle, mesh, count) || !count) return MHWI_PREVIEW_REJECTED;
        const auto* preview = installed_equipment.find(equipment_catalogue(part), mesh, part);
        if (!preview) return MHWI_PREVIEW_REJECTED;
        file = preview->file;
        registered_model = preview->data.model;
    }

    Submesh target{};
    TargetId id;
    std::string reason;
    const auto result = installed_equipment.read(file, target, id, reason, registered_model);
    std::lock_guard lock(state_mutex);
    uint32_t count{};
    if (!runtime_ready.load() || !equipment_mesh(handle, mesh, count) || !count) return MHWI_PREVIEW_REJECTED;
    if (result != MHWI_PREVIEW_LOADED) {
        log("equipment reload retained file=%s result=%d reason=%s\n", file.u8string().c_str(), result, reason.c_str());
        return result;
    }
    auto& preview = *installed_equipment.find(equipment_catalogue(part), mesh, part);
    if (target.model != preview.data.model || target.lod0 != mesh || !same_geometry(target.geometry, preview.data.geometry))
        return MHWI_PREVIEW_RETAINED_BASE_MISMATCH;
    std::map<std::string, float> previous;
    for (size_t i = 0; i < preview.weights.size(); ++i) {
        const auto& name = preview.data.keys[i].name;
        previous.emplace(name, preview.weights[i]);
    }
    std::vector<float> retained;
    for (const auto& key : target.keys) retained.push_back(previous[key.name]);
    preview.data = std::move(target);
    ++preview.revision;
    preview.weights = std::move(retained);
    ++installed_equipment.reloads[part];
    return MHWI_PREVIEW_LOADED;
}
