// Installed equipment catalogue, published before mesh resources are observed.
namespace {
using mhwi::equipment::EquipmentFileError;
std::vector<EquipmentFileError> file_errors; // Published once, before equipment_reader_ready.

void register_equipment_file(const std::filesystem::path& file, mhwi::equipment::Submesh target,
                             mhwi::equipment::TargetId id) {
    using namespace mhwi::equipment;
    const auto key_count = target.keys.size();
    Preview preview{file, std::move(target), std::vector<float>(key_count), mhwi::draw_geometry.size()};
    mhwi::draw_geometry.push_back(preview.data.geometry);
    installed_equipment.previews.emplace(std::move(id), std::move(preview));
}

void discover_installed_equipment() {
    mhwi::equipment::EquipmentInstallation installation;
    installation.discover({installed_equipment.native, &installed_equipment.packed, &installed_equipment.extracted});
    for (auto& error : installation.errors) {
        log("equipment load failed file=%s reason=%s\n", error.path.c_str(), error.reason.c_str());
        file_errors.push_back(std::move(error));
    }
    for (auto& [id, shape] : installation.shapes) {
        register_equipment_file(shape.file, std::move(shape.data), id);
    }
}
}
