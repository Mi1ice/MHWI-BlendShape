// cl /std:c++17 /EHsc /utf-8 check_equipment_shapes.cpp bcrypt.lib
#include "../runtime/src/equipment_installation.h"
#include <iostream>

int wmain(int argc, wchar_t** argv) {
    using namespace mhwi::equipment;
    namespace fs = std::filesystem;
    const bool query = argc >= 3 && std::wstring(argv[2]) == L"--mesh";
    if (argc < 2 || (query && argc != 5)) {
        std::cerr << "Usage: check_equipment_shapes ROOT [FILE ... | --mesh MODEL LOD0_ORDINAL]\n";
        return 2;
    }
    const fs::path root = fs::absolute(argv[1]);
    PackedGeometry packed;
    fs::path extracted;
    load_stock_sources(GetModuleHandleW(nullptr), packed, extracted);
    const ModelSource source{root, &packed, &extracted};
    EquipmentInstallation installation;
    std::set<fs::path> directories;
    int result = 0;
    if (query || argc == 2) installation.discover(source);
    else for (int i = 2; i < argc; ++i) {
        const fs::path file = fs::absolute(argv[i]);
        try {
            if (!fs::exists(file)) throw std::runtime_error("cannot open shape file");
            if (directory_slot(resource_directory(file.parent_path(), root)).empty() ||
                _wcsicmp(file.extension().c_str(), L".mhwishape"))
                throw std::runtime_error("expected .mhwishape in equipment model directory");
            directories.insert(file.parent_path().lexically_normal());
        } catch (const std::exception& error) {
            std::cerr << file.u8string() << ": " << error.what() << '\n';
            result = 1;
        }
    }
    for (const auto& dir : directories) installation.read_directory(source, dir);
    const char* statuses[] = {"unconfigured", "loaded", "unreadable", "invalid", "base_mismatch"};
    for (const auto& error : installation.errors) {
        std::cerr << statuses[error.status] << ' ' << error.path << ": ";
        if (error.stage) std::cerr << error.stage << ' ';
        if (error.requested) std::cerr << "requested=" << error.requested << " available=" << error.available << ' ';
        std::cerr << error.reason << '\n';
        for (const auto& [model, ordinal] : error.targets)
            if (!model.empty()) {
                std::cerr << "  " << model;
                if (ordinal != UINT_MAX) std::cerr << " LOD0/" << ordinal;
                std::cerr << '\n';
            }
        result = 1;
    }
    if (query) {
        try {
            const auto model = normalized_model_path(fs::path(argv[3]).generic_u8string());
            slot_for(model);
            const auto ordinal = number(fs::path(argv[4]).u8string());
            if (ordinal >= UINT16_MAX) throw std::runtime_error("invalid LOD0 ordinal");
            const TargetId id{model, static_cast<unsigned>(ordinal)};
            const auto status = installation.shapes.count(id) ? unsigned(MHWI_DATA_LOADED) : missing_mesh_status(installation.errors, id);
            std::cout << statuses[status] << ' ' << model << " LOD0/" << ordinal << '\n';
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            return 2;
        }
        return result;
    }
    for (const auto& entry : installation.shapes) {
        const auto& target = entry.second.data;
        std::cout << target.slot << ' ' << target.model << " LOD0/" << target.lod0
                  << " record " << target.geometry.record << " vertices " << target.geometry.vertices;
        for (const auto& key : target.keys) std::cout << ' ' << std::quoted(key.name);
        std::cout << '\n';
    }
    return result;
}
