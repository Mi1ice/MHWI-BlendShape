// Independent caller. The offline host supplies the startup and player-memory fixture.
#include "../include/equipment_api.h"
#include "../../examples/equipment_command.h"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

extern "C" __declspec(dllimport) void wear_v3_fixture();
extern "C" __declspec(dllimport) void change_v3_wear(unsigned part, const char* model);

namespace fs = std::filesystem;
const EquipmentCommandApi api{MHWI_SetEquipmentKey, MHWI_SetEquipmentKeys, MHWI_GetEquipmentKeyWeight,
    MHWI_ReloadEquipmentPreviewChecked, MHWI_EquipmentMesh, MHWI_EquipmentKeyName, MHWI_EquipmentWear};

uint64_t selection(unsigned part) {
    MHWI_EquipmentInfo info{};
    assert(MHWI_EquipmentAt(part, &info));
    return info.generation;
}

void reload_and_wear(const fs::path& file, MHWI_EquipmentInfo arm) {
    constexpr unsigned mesh = 1;
    const auto wear = MHWI_EquipmentWear(arm.generation);
    auto handle = arm.generation;
    auto weight = [&](unsigned key) {
        float value{};
        assert(MHWI_GetEquipmentKeyWeight(handle, mesh, key, &value));
        return value;
    };
    assert(wear && write_named_key(api, handle, mesh, "抬起", .75f) == NamedWriteResult::accepted);
    const auto revised = file.parent_path() / "reordered.fixture";
    auto restore = [&] { fs::copy_file(revised, file, fs::copy_options::overwrite_existing); };
    restore();
    assert(api.reload(handle, mesh) == MHWI_PREVIEW_LOADED);
    handle = selection(MHWI_ARMS);
    assert(handle != arm.generation && MHWI_EquipmentWear(handle) == wear);
    assert(!MHWI_SetEquipmentKey(arm.generation, mesh, 0, 1));
    uint32_t count{};
    assert(MHWI_EquipmentMesh(handle, mesh, &count) && count == 3);
    const char* names[] = {"local patch", "new", "抬起"};
    for (uint32_t i = 0; i < count; ++i) {
        char name[32]{};
        assert(MHWI_EquipmentKeyName(handle, mesh, i, name, sizeof(name)) == std::strlen(names[i]) + 1);
        assert(!std::strcmp(name, names[i]));
    }
    assert(weight(0) == .25f && weight(1) == 0 && weight(2) == .75f);
    assert(write_named_key(api, handle, mesh, "抬起", .5f) == NamedWriteResult::accepted && weight(2) == .5f);

    auto retained = [&](int reason, const char* message) {
        std::istringstream request("1 reload " + std::to_string(handle) + " 1");
        std::ostringstream reply;
        uint64_t serial{};
        run_equipment_command(request, reply, serial, api);
        const auto expected = "result=" + std::to_string(reason) + "\n" + message +
                              "; still previewing last successful version";
        assert(reply.str().find(expected) != std::string::npos);
        assert(selection(MHWI_ARMS) == handle && MHWI_EquipmentWear(handle) == wear);
        assert(weight(0) == .25f && weight(1) == 0 && weight(2) == .5f);
        restore();
        assert(api.reload(handle, mesh) == MHWI_PREVIEW_LOADED);
        const auto next = selection(MHWI_ARMS);
        assert(next != handle && MHWI_EquipmentWear(next) == wear);
        handle = next;
    };
    fs::remove(file);
    retained(MHWI_PREVIEW_RETAINED_UNREADABLE, "cannot read shape file");
    std::ofstream(file) << "broken\n";
    retained(MHWI_PREVIEW_RETAINED_INVALID, "invalid shape file");
    fs::copy_file(file.parent_path() / "mismatch.fixture", file, fs::copy_options::overwrite_existing);
    retained(MHWI_PREVIEW_RETAINED_BASE_MISMATCH, "base mesh mismatch");

    change_v3_wear(MHWI_BODY, "pl/m_equip/pl001_0000/body/mod/m_body001_0000.mod3");
    const auto body = selection(MHWI_BODY);
    MHWI_EquipmentWrite group[] = {{body, mesh, 0, .625f}, {handle, mesh, 2, .875f}};
    assert(MHWI_SetEquipmentKeys(group, 2, nullptr) == MHWI_GROUP_ACCEPTED && weight(2) == .875f);
    group[0].weight = 1;
    change_v3_wear(MHWI_ARMS, "pl/m_equip/pl002_0000/arm/mod/m_arm002_0000.mod3");
    uint32_t failed{};
    assert(MHWI_SetEquipmentKeys(group, 2, &failed) == MHWI_GROUP_STALE && failed == MHWI_ARMS);
    float value{};
    assert(MHWI_GetEquipmentKeyWeight(body, mesh, 0, &value) && value == .625f);
    handle = selection(MHWI_ARMS);
    assert(weight(0) == 0 && weight(1) == 0);
    change_v3_wear(MHWI_ARMS, arm.model_path);
    handle = selection(MHWI_ARMS);
    assert(MHWI_EquipmentWear(handle) && MHWI_EquipmentWear(handle) != wear);
    assert(MHWI_SetEquipmentKeys(group, 2, &failed) == MHWI_GROUP_STALE && failed == MHWI_ARMS);
    assert(weight(0) == 0 && weight(1) == 0 && weight(2) == 0);
}

int main(int argc, char** argv) {
    assert(argc == 2 || argc == 3);
    wear_v3_fixture();
    MHWI_EquipmentInfo info{};
    assert(MHWI_EquipmentAt(MHWI_ARMS, &info) && info.mesh_count == 2);
    assert(!std::strcmp(info.model_path, "pl/m_equip/pl001_0000/arm/mod/m_arm001_0000.mod3"));
    uint32_t count{};
    assert(MHWI_EquipmentMesh(info.generation, 0, &count) && count == 0);
    assert(MHWI_EquipmentMesh(info.generation, 1, &count) && count == std::strtoul(argv[1], nullptr, 10));
    if (!count) return 0;

    uint32_t lift = count, patch = count;
    for (uint32_t i = 0; i < count; ++i) {
        char name[64]{};
        assert(MHWI_EquipmentKeyName(info.generation, 1, i, name, sizeof(name)) <= sizeof(name));
        if (!std::strcmp(name, "抬起")) lift = i;
        if (!std::strcmp(name, "local patch")) patch = i;
    }
    assert(lift == 0 && patch == 1);
    auto expect = [&](uint32_t key, float weight) {
        float value = -1;
        assert(MHWI_GetEquipmentKeyWeight(info.generation, 1, key, &value) && value == weight);
    };
    expect(lift, 0);
    expect(patch, 0);
    assert(MHWI_SetEquipmentKey(info.generation, 1, patch, .25f));
    assert(MHWI_SetEquipmentKey(info.generation, 1, lift, .75f));
    expect(lift, .75f);
    expect(patch, .25f);
    assert(MHWI_SetEquipmentKey(info.generation, 1, lift, 0));
    expect(lift, 0);
    expect(patch, .25f);
    if (argc == 3) reload_and_wear(argv[2], info);
}
