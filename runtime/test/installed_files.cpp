// Cold start with a game executable and a plugin in the actual installation layout.
#include "equipment_api_host.h"
#include "../src/equipment_startup.inc"

int wmain(int argc, wchar_t** argv) {
    assert(argc == 2);
    const bool loaded = std::wstring(argv[1]) == L"loaded";
    const auto root = module_file(nullptr).parent_path();
    const auto dll = root / L"nativePC/plugins/MHWI-BlendShape.dll";
    auto module = LoadLibraryExW(dll.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    assert(module);
    SetEnvironmentVariableW(L"MHWI_PACKED_MODEL_ROOT", nullptr);
    equipment_reader_ready.store(false);
    assert(load_equipment_files(module) && equipment_reader_ready.load());
    init_player();
    equip(0x500000, "pl/f_equip/pl014_0000/arm/mod/f_arm014_0000.mod3", {1}, MHWI_ARMS);
    for (int i = 0; i < 2; ++i) {
        MHWI_EquipmentInfo info{};
        uint32_t count{}, status{};
        assert(MHWI_EquipmentAt(MHWI_ARMS, &info) && info.mesh_count == 1);
        assert(MHWI_EquipmentMesh(info.generation, 0, &count) && count == (loaded ? 1u : 0u));
        assert(MHWI_EquipmentMeshStatus(info.generation, 0, &status));
        assert(status == unsigned(loaded ? MHWI_DATA_LOADED : MHWI_DATA_UNCONFIGURED));
        if (loaded) {
            char name[16]{};
            assert(MHWI_EquipmentKeyName(info.generation, 0, 0, name, sizeof(name)) && std::string(name) == "lift");
        }
        assert(!MHWI_EquipmentFileError(0, &status, nullptr, 0));
    }
    FreeLibrary(module);
    std::cout << "PASS cold start: wrist keys=" << loaded << ", no conflicts or file errors\n";
}
