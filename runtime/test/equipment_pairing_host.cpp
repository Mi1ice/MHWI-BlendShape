#include "equipment_api_host.h"
#include "../src/equipment_startup.inc"

namespace {
MHWI_EquipmentInfo wear_model(const std::string& model, unsigned mesh) {
    using namespace mhwi::equipment;
    const auto slot = slot_for(model);
    unsigned part = 0;
    while (part < MHWI_EQUIPMENT_SLOTS && slot != part_names[part]) ++part;
    assert(part < MHWI_EQUIPMENT_SLOTS);
    equip(0x500000 + part * 0x10000, model.c_str(), mesh ? std::vector<uint16_t>{1,2,1} : std::vector<uint16_t>{1}, part);
    MHWI_EquipmentInfo info{};
    assert(MHWI_EquipmentAt(part, &info) && model == info.model_path);
    return info;
}
}

int main(int argc, char** argv) {
    assert(argc == 4);
    load_equipment_files(GetModuleHandleW(nullptr));
    init_player();
    const auto healthy = wear_model(argv[3], 0);
    char key[16]{};
    assert(MHWI_EquipmentKeyName(healthy.generation, 0, 0, key, sizeof(key)) && std::string(key) == "lift");
    assert(MHWI_SetEquipmentKey(healthy.generation, 0, 0, .625f));
    const unsigned mesh = static_cast<unsigned>(std::stoul(argv[2]));
    const auto target = wear_model(argv[1], mesh);
    uint32_t status{}, count{};
    assert(MHWI_EquipmentMeshStatus(target.generation, mesh, &status));
    assert(MHWI_EquipmentMesh(target.generation, mesh, &count));
    assert((count > 0) == (status == MHWI_DATA_LOADED));
    std::cout << "mesh " << status << '\n';
    for (unsigned i = 0; ; ++i) {
        const auto bytes = MHWI_EquipmentFileError(i, &status, nullptr, 0);
        if (!bytes) break;
        std::vector<char> path(bytes);
        assert(MHWI_EquipmentFileError(i, &status, path.data(), bytes) == bytes);
        std::cout << "error " << status << ' ' << path.data() << '\n';
    }
    float value{};
    assert(MHWI_GetEquipmentKeyWeight(healthy.generation, 0, 0, &value) && value == .625f);
    assert(MHWI_SetEquipmentKey(healthy.generation, 0, 0, .25f));
    assert(MHWI_GetEquipmentKeyWeight(healthy.generation, 0, 0, &value) && value == .25f);
}
