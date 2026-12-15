// Refresh runs under the caller's state_mutex. Reload takes it separately for
// target acquisition and publication, never for file I/O or candidate preparation.
namespace {
void revoke_wear(unsigned part) noexcept {
    equipment_weights.revoke(part);
    invalidate_pending(part);
}
void publish_wear(unsigned part, mhwi::equipment::SlotChange& next, WearWeights&& weights) noexcept {
    auto& current = mutable_slot(part);
    current.publish(next);
    equipment_weights.publish_wear(part, std::move(weights));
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
bool equipment_mesh(uint64_t handle, uint32_t mesh, uint32_t& key_count) {
    refresh_equipment();
    return current_equipment_mesh(handle, mesh, key_count) == MHWI_GROUP_ACCEPTED;
}

int reload_equipment(uint64_t handle, uint32_t mesh) {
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
    const auto destination = equipment_weights.migration_target(part, mesh, preview);
    if (slot.generation != generation || &preview != observed || preview.revision != revision || !destination)
        return MHWI_PREVIEW_REJECTED;
    if (result != MHWI_PREVIEW_LOADED) return result;
    if (!preview.matches_reload(target, mesh)) return MHWI_PREVIEW_RETAINED_BASE_MISMATCH;
    migration.fill_latest(preview.data, *destination);
    try {
        candidate.publish(&preview.charge);
    } catch (const mhwi::author::Limit& e) {
        log_author(e.stage, preview.label.c_str(), "budget", e.request, e.available);
        return MHWI_PREVIEW_RETAINED_TOO_LARGE;
    }
    // The transfer was the last fallible step. Retire both payloads after unlocking.
    installed_equipment.publish_reload(preview, target, candidate);
    equipment_weights.publish_migration(*destination, migration, preview.revision);
    slot.advance_selection();
#ifdef MHWI_AUTHOR_TEST
    if (mhwi::author::observe_retired)
        mhwi::author::observe_retired(target.keys.size(), migration.values.size());
#endif
    return MHWI_PREVIEW_LOADED;
}
}
