// A separate caller linked only to the public API and the offline scenario entry.
#include "../include/equipment_api.h"
#include <cstring>
#include <vector>

static bool read_weight(unsigned part, unsigned mesh, const char* name, float* out) {
    MHWI_EquipmentInfo info{};
    uint32_t count{};
    if (!MHWI_EquipmentAt(part, &info) || !MHWI_EquipmentMesh(info.generation, mesh, &count)) return false;
    for (unsigned key = 0; key < count; ++key) {
        const auto size = MHWI_EquipmentKeyName(info.generation, mesh, key, nullptr, 0);
        std::vector<char> label(size);
        if (!size || MHWI_EquipmentKeyName(info.generation, mesh, key, label.data(), size) != size) return false;
        if (!std::strcmp(label.data(), name)) return MHWI_GetEquipmentKeyWeight(info.generation, mesh, key, out) != 0;
    }
    return false;
}

extern "C" __declspec(dllimport) void test_submeshes(int, char**, decltype(&read_weight));
int main(int argc, char** argv) {
    test_submeshes(argc, argv, &read_weight);
}
