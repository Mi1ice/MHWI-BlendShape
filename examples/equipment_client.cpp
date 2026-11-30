#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <vector>
#include "equipment_command.h"

// Independent in-game caller. The model and all key names come from the DLL.
static const char* status_name(uint32_t status) {
    constexpr const char* names[] = {"unconfigured", "loaded", "unreadable", "invalid_file", "base_mismatch"};
    return status < ARRAYSIZE(names) ? names[status] : "unknown";
}

static DWORD WINAPI run(void*) {
    wchar_t folder[32768];
#ifdef MHWI_SECOND_CLIENT
    constexpr auto directory = L"MHWI_EQUIPMENT_SECOND_SAMPLE_DIR";
#else
    constexpr auto directory = L"MHWI_EQUIPMENT_SAMPLE_DIR";
#endif
    auto length = GetEnvironmentVariableW(directory, folder, ARRAYSIZE(folder));
    if (!length || length >= ARRAYSIZE(folder)) return 0;
    const std::filesystem::path root(folder);
    std::ofstream log(root / "client.txt", std::ios::app);
    HMODULE host{};
    while (!(host = GetModuleHandleW(L"MHWI-BlendShape.dll"))) Sleep(250);
    // Resolve the public equipment API from the running host.
#pragma warning(push)
#pragma warning(disable:4191)
    auto current = reinterpret_cast<decltype(&MHWI_EquipmentAt)>(GetProcAddress(host, "MHWI_EquipmentAt"));
    auto get_mesh_key_count = reinterpret_cast<decltype(&MHWI_EquipmentMesh)>(GetProcAddress(host, "MHWI_EquipmentMesh"));
    auto name = reinterpret_cast<decltype(&MHWI_EquipmentKeyName)>(GetProcAddress(host, "MHWI_EquipmentKeyName"));
    auto set = reinterpret_cast<decltype(&MHWI_SetEquipmentKey)>(GetProcAddress(host, "MHWI_SetEquipmentKey"));
    auto group = reinterpret_cast<decltype(&MHWI_SetEquipmentKeys)>(GetProcAddress(host, "MHWI_SetEquipmentKeys"));
    auto wear = reinterpret_cast<decltype(&MHWI_EquipmentWear)>(GetProcAddress(host, "MHWI_EquipmentWear"));
    auto get = reinterpret_cast<decltype(&MHWI_GetEquipmentKeyWeight)>(GetProcAddress(host, "MHWI_GetEquipmentKeyWeight"));
    auto reload = reinterpret_cast<decltype(&MHWI_ReloadEquipmentPreviewChecked)>(GetProcAddress(host, "MHWI_ReloadEquipmentPreviewChecked"));
    auto mesh_status = reinterpret_cast<decltype(&MHWI_EquipmentMeshStatus)>(GetProcAddress(host, "MHWI_EquipmentMeshStatus"));
    auto file_error = reinterpret_cast<decltype(&MHWI_EquipmentFileError)>(GetProcAddress(host, "MHWI_EquipmentFileError"));
#pragma warning(pop)
    if (!current || !get_mesh_key_count || !name || !set || !get || !mesh_status || !file_error) { log << "missing equipment API\n"; return 1; }
    const EquipmentCommandApi commands{set, group, get, reload, get_mesh_key_count, name, wear};
    uint64_t previous_selections[MHWI_EQUIPMENT_SLOTS], serial = 0;
    for (auto& handle : previous_selections) handle = UINT64_MAX;
    uint32_t next_error = 0;
    for (;; Sleep(100)) {
        uint32_t status{};
        while (auto bytes = file_error(next_error, &status, nullptr, 0)) {
            std::vector<char> path(bytes);
            if (file_error(next_error, &status, path.data(), bytes) != bytes) break;
            log << "file " << std::quoted(path.data()) << " status=" << status_name(status) << std::endl;
            ++next_error;
        }
        for (uint32_t part = 0; part < MHWI_EQUIPMENT_SLOTS; ++part) {
            MHWI_EquipmentInfo equipment_info{};
            current(part, &equipment_info);
            const auto selection_handle = equipment_info.generation;
            if (selection_handle != previous_selections[part]) {
                log << equipment_parts[part] << ' ' << selection_handle << ' ' << std::quoted(equipment_info.model_path)
                    << " mesh_count=" << equipment_info.mesh_count << '\n';
                bool complete = true;
                for (uint32_t mesh = 0; mesh < equipment_info.mesh_count && complete; ++mesh) {
                    uint32_t key_count{};
                    complete = get_mesh_key_count(selection_handle, mesh, &key_count) != 0;
                    if (!complete) break;
                    complete = mesh_status(selection_handle, mesh, &status) != 0;
                    if (!complete) break;
                    log << "  mesh " << mesh << " keys=" << key_count << " status=" << status_name(status) << '\n';
                    for (uint32_t key = 0; key < key_count; ++key) {
                        std::vector<char> label(name(selection_handle, mesh, key, nullptr, 0));
                        if (label.empty() || name(selection_handle, mesh, key, label.data(),
                            static_cast<uint32_t>(label.size())) != label.size()) { complete = false; break; }
                        log << "    key " << key << ' ' << std::quoted(label.data()) << '\n';
                    }
                }
                if (complete) previous_selections[part] = selection_handle;
                log.flush();
            }
        }
        std::ifstream input(root / "control.txt");
        if (run_equipment_command(input, log, serial, commands)) return 0;
    }
}
BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        if (HANDLE worker = CreateThread(nullptr, 0, run, nullptr, 0, nullptr)) CloseHandle(worker);
    }
    return TRUE;
}
