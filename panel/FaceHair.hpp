#pragma once
#include "Configuration.hpp"
#include <atomic>
#include <chrono>

namespace morphgui::visibility {
using Clock = std::chrono::steady_clock;
using Address = uintptr_t;
namespace cfg = panel::config;
constexpr DWORD discoveryMs = 50, renewalMs = 16;
constexpr auto lifetime = std::chrono::milliseconds(100);

struct Grant {
    uint64_t target{};
    Address player{};
    std::array<uint64_t, MHWI_EQUIPMENT_SLOTS> wear{};
    Clock::time_point until{};
    bool operator==(const Grant&) const = default;

    bool requested() const {
        for (auto id : wear) if (id) return true;
        return false;
    }
};

inline Grant requests(const cfg::Configuration& config) {
    Grant result;
    if (const auto& selection = config.snapshot()) {
        result.target = selection->target_id;
        result.player = selection->player_address;
        for (uint32_t i = 0; i < result.wear.size(); ++i) {
            const auto* slot = config.current(i);
            if (slot && slot->ready() && slot->value.equipment.hideFaceHair)
                result.wear[i] = slot->id.wear;
        }
    }
    return result;
}

enum class Status { Pending, Ready, Legacy, Unsupported, Conflict, Failed, Unsafe };

struct Filter {
    // Worker owns status and the only writes to published. Disable can also
    // run on a renderer thread, including while the Worker is in file I/O.
    Status status{};
    std::atomic_bool disabled{};
    SRWLOCK gate = SRWLOCK_INIT;
    Grant published{};
    std::atomic_uint64_t revision{};
    Clock::time_point checked{};

    void publish(Grant next) {
        if (!next.requested() || status != Status::Ready || disabled || Clock::now() >= next.until)
            next = {};
        if (published == next) return;
        AcquireSRWLockExclusive(&gate);
        if (published.player != next.player || published.target != next.target || published.wear != next.wear)
            ++revision;
        published = next;
        ReleaseSRWLockExclusive(&gate);
    }

    // Drop invalid contributors before loading any new configuration.
    void observe(const MHWI_CharacterSnapshot* live, Clock::time_point when, const cfg::Configuration& config) {
        checked = when;
        if (!published.target) return;
        if (!live || live->target_id != published.target || live->player_address != published.player) {
            publish({});
            return;
        }
        auto retained = published;
        for (uint32_t i = 0; i < retained.wear.size(); ++i) {
            const auto* slot = config.current(i);
            const auto& info = live->equipment[i];
            if (!slot || retained.wear[i] != live->wear[i] || !info.generation ||
                strnlen_s(info.model_path, sizeof(info.model_path)) != slot->id.file.model.size() ||
                slot->id.file.model != info.model_path) retained.wear[i] = 0;
        }
        publish(retained);
    }

    void renew(const cfg::Configuration& config) {
        auto next = requests(config);
        next.until = checked + lifetime;
        publish(next);
    }

    template<class Owns, class Original, class Now = decltype(&Clock::now)>
    void draw(Owns owns, Original original, Now now = Clock::now) {
        if (!disabled && TryAcquireSRWLockShared(&gate)) {
            const auto copy = published;
            const auto version = revision.load();
            ReleaseSRWLockShared(&gate);
            if (copy.target && copy.player && copy.requested() && now() < copy.until &&
                owns(copy.player) && !disabled && revision == version && now() < copy.until) return;
        }
        original();
    }

    template<class Hooks>
    void maintain(Hooks& hooks, bool requested) {
        if (disabled || (status == Status::Pending && !requested)) return;
        const bool installed = status == Status::Ready;
        if (!installed && status != Status::Pending) return;
        unsigned count = installed ? 3 : 0;
        bool unsafe = false;
        if (hooks.legacy()) status = Status::Legacy;
        else if (!installed && !hooks.supported()) status = Status::Unsupported;
        else if (!hooks.matches(installed)) status = Status::Conflict;
        else {
            if (installed) return;
            while (count < 3 && hooks.replace(count, true, unsafe)) ++count;
            if (count == 3 && !hooks.legacy() && hooks.matches(true)) {
                status = Status::Ready;
                return;
            }
            status = Status::Failed;
        }
        publish({});
        if (!count && !unsafe) return;
        // A protection restore failure can leave the last CAS installed.
        if (unsafe && count < 3) ++count;
        while (count) hooks.replace(--count, false, unsafe);
        if (unsafe || hooks.remaining()) status = Status::Unsafe;
    }
};
}
