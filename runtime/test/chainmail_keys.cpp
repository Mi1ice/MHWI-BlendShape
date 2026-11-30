// Exercise the stock chainmail keys through the public equipment API.
#include "equipment_api_host.h"

int main(int argc, char** argv) {
    assert(argc == 4);
    std::ifstream packed(argv[2]);
    assert(packed);
    installed_equipment.packed.read(packed);
    const std::filesystem::path source(argv[1]);
    installed_equipment.native = std::filesystem::current_path() / "chainmail-preview";
    const auto installed = installed_equipment.native / "pl/f_equip/pl014_0000/body/mod" / source.filename();
    std::filesystem::create_directories(installed.parent_path());
    std::filesystem::copy_file(source, installed);
    assert(load_fixture_file(installed));
    init_player();
    constexpr auto chainmail = "pl/f_equip/pl014_0000/body/mod/f_body014_0000";
    equip(0x400000, chainmail, {1, 2, 4, 8, 16, 65504});
    MHWI_EquipmentInfo first{}, other{}, again{};
    assert(MHWI_EquipmentAt(MHWI_BODY, &first) && first.mesh_count == 1);
    assert(std::string(first.model_path) == std::string(chainmail) + ".mod3");
    uint32_t keys{};
    assert(MHWI_EquipmentMesh(first.generation, 0, &keys) && keys == 2);
    char name[32]{};
    for (unsigned k = 0; k < keys; ++k) {
        auto size = MHWI_EquipmentKeyName(first.generation, 0, k, nullptr, 0);
        assert(size && MHWI_EquipmentKeyName(first.generation, 0, k, name, sizeof(name)) == size);
        assert(std::string(name) == (k == 0 ? "up" : "patch"));
        assert(MHWI_SetEquipmentKey(first.generation, 0, k, 0.25f * (k + 1)));
    }
    float read{};
    assert(MHWI_GetEquipmentKeyWeight(first.generation, 0, 0, &read) && read == .25f);
    assert(MHWI_GetEquipmentKeyWeight(first.generation, 0, 1, &read) && read == .5f);
    assert(!MHWI_SetEquipmentKey(first.generation, 1, 0, 1));
    assert(!MHWI_SetEquipmentKey(first.generation, 0, 2, 1));
    assert(!MHWI_SetEquipmentKey(first.generation, 0, 0, NAN));
    equip(0x500000, "pl/f_equip/test/body/mod/test", {2, 1, 65535});
    assert(!MHWI_SetEquipmentKey(first.generation, 0, 0, 1)); // before a client rescan
    assert(MHWI_EquipmentAt(MHWI_BODY, &other) && other.mesh_count == 2 && other.generation != first.generation);
    for (unsigned i = 0; i < other.mesh_count; ++i) {
        assert(MHWI_EquipmentMesh(other.generation, i, &keys) && keys == 0);
        assert(!MHWI_SetEquipmentKey(other.generation, i, 0, 1));
    }
    equip(0x400000, chainmail, {1, 2, 4, 8, 16, 65504});
    assert(MHWI_EquipmentAt(MHWI_BODY, &again) && again.generation != first.generation);
    assert(!MHWI_SetEquipmentKey(first.generation, 0, 0, 1));
    for (unsigned k = 0; k < 2; ++k)
        assert(MHWI_GetEquipmentKeyWeight(again.generation, 0, k, &read) && read == 0.f);
    assert(MHWI_SetEquipmentKey(again.generation, 0, 0, 1));
    float weight{};
    assert(MHWI_GetEquipmentKeyWeight(again.generation, 0, 1, &weight) && weight == 0.f);
    const auto& geometry = installed_equipment.previews.at({again.model_path, 0}).data.geometry;
    // A failed reload must leave the last good preview and wear selection usable.
    for (const auto version : {1, 2}) {
        {
            std::ofstream retired(installed);
            retired << "MHWI_SHAPE_DATA_V" << version << " f_body014_0000.mod3 0 0 "
                    << geometry.positions << ' ' << geometry.topology
                    << '\n' << "\"up\" all 0 100 0\n";
            if (version == 2) retired << "end\n\"patch\" all 0 0 5\nend\n";
        }
        assert(!load_fixture_file(installed) && file_errors.back().status == MHWI_DATA_INVALID);
        assert(MHWI_ReloadEquipmentPreviewChecked(again.generation, 0) == MHWI_PREVIEW_RETAINED_INVALID);
        assert(MHWI_GetEquipmentKeyWeight(again.generation, 0, 0, &weight) && weight == 1.f);
    }
    for (const auto* fixture : {"legacy-v1.mhwishape", "paolumu-poc5.mhwishape", "arms-poc6.mhwishape"}) {
        std::filesystem::copy_file(std::filesystem::path(argv[3]) / fixture, installed,
                                   std::filesystem::copy_options::overwrite_existing);
        assert(MHWI_ReloadEquipmentPreviewChecked(again.generation, 0) == MHWI_PREVIEW_RETAINED_INVALID);
        assert(MHWI_GetEquipmentKeyWeight(again.generation, 0, 0, &weight) && weight == 1.f);
    }
    const auto wear = MHWI_EquipmentWear(again.generation);
    std::filesystem::copy_file(argv[1], installed, std::filesystem::copy_options::overwrite_existing);
    assert(MHWI_ReloadEquipmentPreviewChecked(again.generation, 0) == MHWI_PREVIEW_LOADED);
    const MHWI_EquipmentWrite stale{again.generation, 0, 0, .5f};
    assert(MHWI_SetEquipmentKeys(&stale, 1, nullptr) == MHWI_GROUP_STALE);
    assert(MHWI_EquipmentAt(MHWI_BODY, &again) && MHWI_EquipmentWear(again.generation) == wear);
    assert(MHWI_GetEquipmentKeyWeight(again.generation, 0, 0, &weight) && weight == 1.f);
    std::filesystem::remove(installed);
    put(fixture_bridge + 0x60, Address{0});
    assert(!MHWI_EquipmentAt(MHWI_BODY, &again) && !MHWI_SetEquipmentKey(again.generation, 0, 0, 1));
    std::cout << "PASS generic up/patch, scoped weights, stale wear fresh zero weights, rejected V1/V2 and reload\n";
}
