#pragma once
#include "FaceHair.hpp"

namespace morphgui::visibility {
using Draw = void (*)(Address, void*);
enum Part : unsigned { Face, Hair, Lens };
struct Entry { Address table, draw; };
constexpr Entry entries[] = {
    {0x3451520, 0x204c510}, {0x34a7560, 0x20498a0}, {0x3505e98, 0x1f9b160}
};

inline Address field(Address object, Address offset = 0) {
    return *reinterpret_cast<const volatile Address*>(object + offset);
}

inline int accessFault(DWORD code) {
    return code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR ||
        code == EXCEPTION_GUARD_PAGE ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
}

inline bool owns(Address game, Address owner, Part part, Address unit) {
    __try {
        if (!owner || !unit || field(owner) != game + 0x34a6d18 ||
            field(unit) != game + entries[part].table) return false;
        const auto parts = field(owner, 0x126c8);
        if (!parts || field(parts) != game + 0x324a830 ||
            field(parts, 0x60) != owner || field(parts, 0xf0) != owner) return false;
        if (part == Hair) return unit == field(parts, 0x370);
        const auto face = field(parts, 0x3f0);
        if (part == Face) return unit == face;
        return face && field(face) == game + entries[Face].table && unit == field(face, 0x9c8);
    } __except (accessFault(GetExceptionCode())) {
        return false;
    }
}

inline bool replaceSlot(void** location, void* expected, void* desired, bool& unsafe) {
    DWORD previous{}, unused{};
    if (!VirtualProtect(location, sizeof(void*), PAGE_READWRITE, &previous))
        return false;
    // A competing installer may restore read-only access before the exchange.
    void* found{};
    __try {
        found = InterlockedCompareExchangePointer(location, desired, expected);
    } __except (accessFault(GetExceptionCode())) {
        unsafe = true;
    }
    if (!VirtualProtect(location, sizeof(void*), previous, &unused)) {
        unsafe = true;
        return false;
    }
    return found == expected;
}

struct Hooks {
    Address game;
    Draw callbacks[3];

    bool legacy() const { return GetModuleHandleW(L"FaceHairToggle.dll") != nullptr; }
    bool supported() const {
        if (!game || reinterpret_cast<Address>(GetModuleHandleW(L"MonsterHunterWorld.exe")) != game) return false;
        __try {
            const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(game);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
            const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(game + dos->e_lfanew);
            return nt->Signature == IMAGE_NT_SIGNATURE && nt->FileHeader.TimeDateStamp == 0x66d13cb6 &&
                   nt->OptionalHeader.SizeOfImage == 0x55d3000;
        } __except (accessFault(GetExceptionCode())) {
            return false;
        }
    }
    void** slot(unsigned i) const { return reinterpret_cast<void**>(game + entries[i].table) + 12; }
    void* address(unsigned i, bool ours) const {
        return ours ? reinterpret_cast<void*>(callbacks[i]) : reinterpret_cast<void*>(game + entries[i].draw);
    }
    void* current(unsigned i) const {
        __try {
            return *static_cast<void* volatile*>(slot(i));
        } __except (accessFault(GetExceptionCode())) {
            return nullptr;
        }
    }
    bool matches(bool ours) const {
        for (unsigned i = 0; i < 3; ++i) if (current(i) != address(i, ours)) return false;
        return true;
    }
    bool remaining() const {
        for (unsigned i = 0; i < 3; ++i) {
            const auto value = current(i);
            if (!value || value == address(i, true)) return true;
        }
        return false;
    }
    bool replace(unsigned i, bool install, bool& unsafe) const {
        auto location = slot(i);
        auto expected = address(i, !install);
        return current(i) == expected && replaceSlot(location, expected, address(i, install), unsafe);
    }
};
}
