// Installed equipment catalogue, published before mesh resources are observed.
namespace {
using mhwi::equipment::EquipmentFileError;
mhwi::equipment::FileErrors file_errors; // Published once, before equipment_reader_ready.

uint32_t mesh_data_status(unsigned part, uint32_t mesh, uint32_t key_count) {
    if (key_count) return MHWI_DATA_LOADED;
    const auto& slot = equipment_catalogue(part);
    if (installed_equipment.find(slot, mesh, part)) return MHWI_DATA_BASE_MISMATCH;
    const auto path = mhwi::equipment::model_path(slot.snapshot);
    return mhwi::equipment::missing_mesh_status(file_errors, {path, mesh});
}

void register_equipment_file(const std::filesystem::path& file, mhwi::equipment::Submesh& target,
                             const mhwi::equipment::TargetId& id, mhwi::author::Charge& charge,
                             mhwi::author::Charge& registration) {
    registration.publish();
    charge.publish();
    auto [it, inserted] = installed_equipment.previews.try_emplace(id);
    if (!inserted) throw std::runtime_error("duplicate registration");
    auto& preview = it->second;
    try {
        preview.file = file;
        preview.label = file.u8string();
        preview.record_draw = mhwi::draw_geometry.size();
        mhwi::author::checkpoint("register geometry");
        mhwi::draw_geometry.push_back(target.geometry);
    } catch (...) {
        installed_equipment.previews.erase(it);
        throw;
    }
    static_assert(std::is_nothrow_move_assignable_v<mhwi::equipment::Submesh>);
    preview.data = std::move(target);
    preview.registration.swap(registration);
    preview.charge.swap(charge);
}

void discover_installed_equipment() {
    mhwi::equipment::EquipmentInstallation installation;
    auto undo = [](const mhwi::equipment::TargetId& id) {
        // Only this directory appended records since its first commit.
        mhwi::draw_geometry.pop_back();
        installed_equipment.previews.erase(id);
    };
    installation.discover({installed_equipment.native, &installed_equipment.packed, &installed_equipment.extracted},
                          register_equipment_file, undo);
    for (const auto& error : installation.errors)
        log_author(error.stage ? error.stage : "validation", error.path.c_str(), error.reason.c_str(),
                   error.requested, error.available);
    file_errors.swap(installation.errors);
}
}
