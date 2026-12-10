// Check the production DLL's five-slot equipment ABI.
#include "../include/equipment_api.h"
#include <cassert>
#include <cstddef>
#include <cstdio>
#include <iterator>
#include <type_traits>
#include <windows.h>

static_assert(std::is_same_v<decltype(&MHWI_EquipmentAt), int (*)(uint32_t, MHWI_EquipmentInfo*)>);
static_assert(std::is_same_v<decltype(&MHWI_EquipmentFileError), uint32_t (*)(uint32_t, uint32_t*, char*, uint32_t)>);
static_assert(std::is_same_v<decltype(&MHWI_EquipmentKeyName), uint32_t (*)(uint64_t, uint32_t, uint32_t, char*, uint32_t)>);
static_assert(std::is_same_v<decltype(&MHWI_EquipmentMesh), int (*)(uint64_t, uint32_t, uint32_t*)>);
static_assert(std::is_same_v<decltype(&MHWI_EquipmentMeshStatus), int (*)(uint64_t, uint32_t, uint32_t*)>);
static_assert(std::is_same_v<decltype(&MHWI_EquipmentWear), uint64_t (*)(uint64_t)>);
static_assert(std::is_same_v<decltype(&MHWI_GetEquipmentKeyWeight), int (*)(uint64_t, uint32_t, uint32_t, float*)>);
static_assert(std::is_same_v<decltype(&MHWI_ReloadEquipmentPreviewChecked), int (*)(uint64_t, uint32_t)>);
static_assert(std::is_same_v<decltype(&MHWI_SetEquipmentKey), int (*)(uint64_t, uint32_t, uint32_t, float)>);
static_assert(std::is_same_v<decltype(&MHWI_SetEquipmentKeys), int (*)(const MHWI_EquipmentWrite*, uint32_t, uint32_t*)>);
static_assert(std::is_same_v<decltype(&MHWI_GetEquipmentMeshEvidence), int (*)(uint64_t, uint32_t, MHWI_MeshEvidence*)>);
static_assert(std::is_same_v<decltype(&MHWI_SetEquipmentWeightOverride), int (*)(uint64_t, uintptr_t, const MHWI_EquipmentWrite*, uint32_t, uint8_t*)>);
static_assert(sizeof(MHWI_MeshEvidence) == 120 && offsetof(MHWI_MeshEvidence, id) == 0 &&
              offsetof(MHWI_MeshEvidence, record) == 8 && offsetof(MHWI_MeshEvidence, vertex_bytes) == 12 &&
              offsetof(MHWI_MeshEvidence, bone_bytes) == 16 && offsetof(MHWI_MeshEvidence, mapping_bytes) == 20 &&
              offsetof(MHWI_MeshEvidence, vertices) == 24 && offsetof(MHWI_MeshEvidence, bones) == 56 &&
              offsetof(MHWI_MeshEvidence, mapping) == 88);

static_assert(sizeof(MHWI_EquipmentInfo) == 112 && offsetof(MHWI_EquipmentInfo, generation) == 0 &&
              offsetof(MHWI_EquipmentInfo, mesh_count) == 8 && offsetof(MHWI_EquipmentInfo, model_path) == 12);
static_assert(sizeof(MHWI_EquipmentWrite) == 24 && offsetof(MHWI_EquipmentWrite, handle) == 0 &&
              offsetof(MHWI_EquipmentWrite, mesh) == 8 && offsetof(MHWI_EquipmentWrite, key) == 12 &&
              offsetof(MHWI_EquipmentWrite, weight) == 16);
static_assert(MHWI_BODY == 0 && MHWI_ARMS == 1 && MHWI_WAIST == 2 && MHWI_HEAD == 3 && MHWI_LEGS == 4 &&
              MHWI_EQUIPMENT_SLOTS == 5 && MHWI_GROUP_REJECTED == 0 && MHWI_GROUP_ACCEPTED == 1 && MHWI_GROUP_STALE == 2);
static_assert(MHWI_DATA_UNCONFIGURED == 0 && MHWI_DATA_LOADED == 1 && MHWI_DATA_UNREADABLE == 2 &&
              MHWI_DATA_INVALID == 3 && MHWI_DATA_BASE_MISMATCH == 4);
static_assert(MHWI_PREVIEW_REJECTED == 0 && MHWI_PREVIEW_LOADED == 1 && MHWI_PREVIEW_RETAINED_UNREADABLE == 2 &&
              MHWI_PREVIEW_RETAINED_INVALID == 3 && MHWI_PREVIEW_RETAINED_BASE_MISMATCH == 4 && MHWI_PREVIEW_RETAINED_TOO_LARGE == 5);

int wmain(int argc, wchar_t** argv) {
    assert(argc == 2);
    HMODULE dll = LoadLibraryW(argv[1]);
    assert(dll);
    assert(!GetProcAddress(dll, "MHWI_SetAutomaticEquipmentKeys"));
    struct Export { WORD ordinal; const char* name; };
    constexpr Export retained[] = {
        {5, "MHWI_EquipmentAt"}, {6, "MHWI_EquipmentFileError"}, {7, "MHWI_EquipmentKeyName"},
        {8, "MHWI_EquipmentMesh"}, {9, "MHWI_EquipmentMeshStatus"}, {10, "MHWI_EquipmentWear"},
        {12, "MHWI_GetEquipmentKeyWeight"}, {15, "MHWI_ReloadEquipmentPreviewChecked"},
        {18, "MHWI_SetEquipmentKey"}, {19, "MHWI_SetEquipmentKeys"},
        {21, "MHWI_GetEquipmentMeshEvidence"}, {22, "MHWI_SetEquipmentWeightOverride"}
    };
    constexpr Export retired[] = {
        {1, "MHWI_ChestKeyName"}, {2, "MHWI_ChestMesh"}, {3, "MHWI_ChestWear"}, {4, "MHWI_CurrentChest"},
        {11, "MHWI_GetChestKeyWeight"}, {13, "MHWI_ReloadChestPreview"}, {14, "MHWI_ReloadChestPreviewChecked"},
        {16, "MHWI_SetChestKey"}, {17, "MHWI_SetChestKeyChecked"}, {20, "MHWI_SetShapeWeight"}
    };
    const auto* image = reinterpret_cast<const BYTE*>(dll);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + dos->e_lfanew);
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!directory.VirtualAddress) return 1;
    const auto* exports = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(image + directory.VirtualAddress);
    const auto* functions = reinterpret_cast<const DWORD*>(image + exports->AddressOfFunctions);
    for (const auto& entry : retired) {
        const DWORD index = entry.ordinal - exports->Base;
        if (GetProcAddress(dll, entry.name) || (index < exports->NumberOfFunctions && functions[index])) {
            std::fprintf(stderr, "Retired export still present: %s @%u\n", entry.name, unsigned(entry.ordinal));
            return 1;
        }
    }
    for (const auto& entry : retained) {
        const auto by_name = GetProcAddress(dll, entry.name);
        if (!by_name || by_name != GetProcAddress(dll, MAKEINTRESOURCEA(entry.ordinal))) {
            std::fprintf(stderr, "Missing or renumbered export: %s @%u\n", entry.name, unsigned(entry.ordinal));
            return 1;
        }
    }
    DWORD occupied = 0;
    for (DWORD i = 0; i < exports->NumberOfFunctions; ++i) occupied += functions[i] != 0;
    if (occupied != std::size(retained) || exports->NumberOfNames != std::size(retained)) {
        std::fprintf(stderr, "Unexpected export count: %lu occupied, %lu named\n", occupied, exports->NumberOfNames);
        return 1;
    }
    std::puts("PASS equipment ABI: original exports retained, retired exports absent, mesh evidence and weight override at 21 and 22");
}
