#pragma once
#include "FaceHairHooks.hpp"
#include <cmath>
#include <cstring>

namespace morphgui::camera {
using visibility::Address;
using visibility::Clock;
using visibility::field;
using ViewFn = float* (*)(Address, float*);
constexpr Address table = 0x3497340, native = 0x1fa0cc0, call = 0x228ee0f;
constexpr unsigned char callBytes[]{0xff,0x90,0x10,1,0,0,0x48,0x8b,0xd0,0x8b,8,0x89,0x8b,0xf0,0,0};
constexpr unsigned char entryBytes[]{0x48,0x8b,0xc4,0x48,0x89,0x58,8,0x57,0x48,0x81,0xec,0x30,1,0,0,0xf3};

struct Scene {
    Address top{}, camera{};
    bool operator==(const Scene&) const = default;
};

inline Scene scene(Address game) {
    __try {
        const auto area = field(game, 0x51c42b8);
        if (!area || field(area) != game + 0x33f8078) return {};
        const auto depth = *reinterpret_cast<const unsigned*>(area + 0x803c);
        if (!depth || depth > 8) return {};
        const auto top = field(area, 0x8048 + 8 * (depth - 1));
        const auto type = top ? field(top) : 0;
        if (!type || type == game + 0x2f108b0) return {}; // Title and save previews.
        const auto system = field(game, 0x51c4400);
        if (!system || field(system) != game + 0x33f82a8 ||
            field(system, 0x50) != game + 0x350d160 ||
            *reinterpret_cast<const unsigned char*>(system + 0x70) != 1) return {};
        const auto camera = field(system, 0x58);
        if (camera && field(camera) == game + table) return {top, camera};
    } __except (visibility::accessFault(GetExceptionCode())) {}
    return {};
}

// The original basis is unchanged. The center maps to (0, 0, -260) in view space.
inline void frame(Address game, Address actor, float* view) {
    __try {
        if (field(actor) != game + 0x34a6d18 ||
            !(*reinterpret_cast<const unsigned char*>(actor + 12) & 0x0e)) return;
        const auto feet = reinterpret_cast<const float*>(actor + 0x160);
        const float x = feet[0], y = feet[1] + 90.f, z = feet[2];
        float translation[3];
        for (int i = 0; i < 3; ++i) {
            translation[i] = -(x * view[i] + y * view[i+4] + z * view[i+8]);
            const float delta = translation[i] - view[12+i];
            if (!std::isfinite(delta) || std::abs(delta) > 2000.f) return;
        }
        translation[2] -= 260.f;
        std::memcpy(view + 12, translation, sizeof translation);
    } __except (visibility::accessFault(GetExceptionCode())) {}
}

struct Preview {
    Address game;
    ViewFn hook;
    bool installed{}, failed{}; // Worker only. Never chain to or replace another hook.
    SRWLOCK gate = SRWLOCK_INIT;
    Scene bound{};
    Address actor{};
    Clock::time_point until{};

    bool matches(Address expected) const {
        __try {
            return field(game + table, 34 * sizeof(Address)) == expected &&
                !std::memcmp(reinterpret_cast<void*>(game + call), callBytes, sizeof callBytes) &&
                !std::memcmp(reinterpret_cast<void*>(game + native), entryBytes, sizeof entryBytes);
        } __except (visibility::accessFault(GetExceptionCode())) { return false; }
    }

    void publish(Scene next = {}, const MHWI_CharacterSnapshot* live = nullptr, Clock::time_point checked = {}) {
        AcquireSRWLockExclusive(&gate);
        bound = next;
        actor = live && live->target_id ? live->player_address : 0;
        until = checked + visibility::lifetime;
        ReleaseSRWLockExclusive(&gate);
    }

    void maintain(bool open) {
        if (failed || (!open && !installed)) return;
        const auto original = game + native, ours = reinterpret_cast<Address>(hook);
        auto slot = reinterpret_cast<void**>(game + table) + 34;
        bool unsafe{};
        if (open && !installed && matches(original)) {
            installed = visibility::replaceSlot(slot, reinterpret_cast<void*>(original),
                reinterpret_cast<void*>(ours), unsafe);
        }
        if (open && installed && !unsafe && matches(ours)) return;
        publish();
        failed = open;
        if (installed || unsafe) {
            if (!visibility::replaceSlot(slot, reinterpret_cast<void*>(ours),
                reinterpret_cast<void*>(original), unsafe) || unsafe) failed = true;
            installed = false;
        }
    }

    void apply(Address caller, Address camera, float* view) {
        if (caller != game + call + 6 || !camera || !view || !TryAcquireSRWLockShared(&gate)) return;
        if (actor && bound.camera == camera && Clock::now() < until &&
            matches(reinterpret_cast<Address>(hook)) && scene(game) == bound)
            frame(game, actor, view);
        ReleaseSRWLockShared(&gate);
    }
};
}
