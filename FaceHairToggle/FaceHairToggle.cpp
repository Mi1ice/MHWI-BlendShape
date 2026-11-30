#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <cstdint>

namespace {
using Address = std::uintptr_t;
using Draw = void (*)(Address unit, void* context);
enum class Part { face, hair, lens };
Address game;
std::atomic_bool hidden{false};

struct DrawEntry {
    Address tableRva;
    Address drawRva;
};
constexpr DrawEntry entries[] = {
    {0x3451520, 0x204c510}, // base face
    {0x34a7560, 0x20498a0}, // equipment attachment, including hair
    {0x3505e98, 0x1f9b160}, // secondary model, including the eye lens
};
template<typename T> T field(Address object, Address offset) {
    return *reinterpret_cast<const T*>(object + offset);
}

// FindMasterPlayer selection from the build's sPlayer table.
// Resolve on the draw call so a costume or scene change cannot leave cached units.
bool isLocalPart(Part part, Address unit) {
    __try {
        const auto manager = field<Address>(game, 0x500eca0);
        if (!manager || field<Address>(manager, 0) != game + 0x33fe5b0) return false;
        const auto master = field<Address>(manager, 0xae40);
        if (!master) return false;
        for (unsigned i = 0; i < 24; ++i) {
            const Address entry = manager + 0x48 + i * 0x740;
            if (field<Address>(entry, 0) != master ||
                (field<int>(entry, 8) < 0 && field<int>(entry, 12) < 0)) continue;
            const auto player = field<Address>(entry, 16);
            if (!player || field<Address>(player, 0) != game + 0x34a6d18) return false;
            const auto parts = field<Address>(player, 0x126c8);
            if (!parts || field<Address>(parts, 0) != game + 0x324a830 ||
                field<Address>(parts, 0x60) != player || field<Address>(parts, 0xf0) != player) return false;
            if (part == Part::hair) return unit == field<Address>(parts, 0x370);
            const auto face = field<Address>(parts, 0x3f0);
            if (part == Part::face) return unit == face;
            return face && field<Address>(face, 0) == game + entries[0].tableRva &&
                unit == field<Address>(face, 0x9c8);
        }
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ?
                EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        // A scene transition can retire the current player before this draw completes.
    }
    return false;
}

template<Part part> void drawPart(Address unit, void* context) {
    if (hidden.load(std::memory_order_relaxed) && isLocalPart(part, unit)) return;
    reinterpret_cast<Draw>(game + entries[static_cast<unsigned>(part)].drawRva)(unit, context);
}

DWORD WINAPI run(void* param) {
    game = reinterpret_cast<Address>(GetModuleHandleW(L"MonsterHunterWorld.exe"));
    if (!game) return 0;
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(game);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(game + dos->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != 0x66d13cb6 || nt->OptionalHeader.SizeOfImage != 0x55d3000)
        return 0;
    constexpr unsigned drawSlot = 12;
    const Draw callbacks[] = {drawPart<Part::face>, drawPart<Part::hair>, drawPart<Part::lens>};
    for (const auto& e : entries)
        if (field<Address>(game + e.tableRva, drawSlot * sizeof(Address)) != game + e.drawRva)
            return 0;
    HMODULE pinned{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            static_cast<LPCWSTR>(param), &pinned)) return 0;
    for (unsigned i = 0; i < 3; ++i) {
        auto slot = reinterpret_cast<void**>(game + entries[i].tableRva) + drawSlot;
        DWORD access{}, unused{};
        if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &access)) return 0;
        auto original = reinterpret_cast<void*>(game + entries[i].drawRva);
        auto previous = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(callbacks[i]), original);
        VirtualProtect(slot, sizeof(void*), access, &unused);
        if (previous != original) return 0;
    }
    bool wasDown = (GetAsyncKeyState('H') & 0x8000) != 0;
    for (;;) {
        const bool down = (GetAsyncKeyState('H') & 0x8000) != 0;
        if (down && !wasDown && (GetAsyncKeyState(VK_CONTROL) & 0x8000)) {
            DWORD owner{};
            GetWindowThreadProcessId(GetForegroundWindow(), &owner);
            if (owner == GetCurrentProcessId()) hidden.store(!hidden.load());
        }
        wasDown = down;
        Sleep(10);
    }
}
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        HANDLE worker = CreateThread(nullptr, 0, run, module, 0, nullptr);
        if (!worker) return FALSE;
        CloseHandle(worker);
    }
    return TRUE;
}
