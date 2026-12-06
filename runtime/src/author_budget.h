#pragma once
#include <algorithm>
#include <cstdint>
#include <exception>
#include <limits>
#include <mutex>
#include <new>
#include <utility>

namespace mhwi::author {
constexpr size_t mib = 1024 * 1024;
struct Limits {
    size_t container = 64*mib, file = 32*mib, model = 64*mib, dense = 64*mib, keys = 1024;
    size_t name = 4096, line = 16384, resident = 512*mib, temporary = 128*mib;
};
#ifdef MHWI_AUTHOR_TEST
inline Limits limits;
inline void (*inject)(const char*) = nullptr;
inline void (*observe_retired)(size_t, size_t) noexcept = nullptr;
inline void checkpoint(const char* stage) { if (inject) inject(stage); }
#else
inline constexpr Limits limits{};
inline void checkpoint(const char*) {}
#endif

struct Limit : std::exception {
    const char* stage;
    uint64_t request, available;
    Limit(const char* at, uint64_t bytes, uint64_t room) noexcept
        : stage(at), request(bytes), available(room) {}
    const char* what() const noexcept override { return stage; }
};
inline size_t checked(uint64_t value, size_t room, const char* stage) {
    if (value > room) throw Limit(stage, value, room);
    return static_cast<size_t>(value);
}
inline size_t multiply(size_t count, size_t unit) {
    if (unit && count > (std::numeric_limits<size_t>::max)()/unit)
        throw Limit("size multiplication", count, (std::numeric_limits<size_t>::max)()/unit);
    return count*unit;
}

struct Ledger {
    std::mutex mutex;
    size_t resident{}, temporary{}, high_resident{}, high_temporary{}, high_total{};
    void sample() noexcept {
        high_resident = (std::max)(high_resident, resident);
        high_temporary = (std::max)(high_temporary, temporary);
        high_total = (std::max)(high_total, resident + temporary);
    }
};
inline Ledger ledger;

// Declare the reservation before its owned containers so they are destroyed first.
class Charge {
    size_t bytes_{};
    bool resident_{};
public:
    Charge() = default;
    Charge(const Charge&) = delete;
    Charge& operator=(const Charge&) = delete;
    Charge(Charge&& other) noexcept
        : bytes_(std::exchange(other.bytes_, 0)), resident_(other.resident_) {}
    Charge& operator=(Charge&& other) noexcept {
        swap(other);
        return *this;
    }
    void swap(Charge& other) noexcept {
        std::swap(bytes_, other.bytes_);
        std::swap(resident_, other.resident_);
    }
    ~Charge() {
        if (bytes_) {
            std::lock_guard lock(ledger.mutex);
            (resident_ ? ledger.resident : ledger.temporary) -= bytes_;
        }
    }
    void add(size_t bytes, const char* stage) {
        std::lock_guard lock(ledger.mutex);
        auto& used = resident_ ? ledger.resident : ledger.temporary;
        checked(bytes, (resident_ ? limits.resident : limits.temporary) - used, stage);
        used += bytes;
        bytes_ += bytes;
        ledger.sample();
    }
    // At replacement the retired payload continues to occupy temporary budget
    // until its owning scope destroys it. Both pool changes are one operation.
    void publish(Charge* retired = nullptr) {
        if (resident_) return;
        std::lock_guard lock(ledger.mutex);
        const size_t old = retired ? retired->bytes_ : 0;
        const size_t next_r = ledger.resident - old;
        const size_t next_t = ledger.temporary - bytes_;
        checked(bytes_, limits.resident - next_r, "resident budget");
        checked(old, limits.temporary - next_t, "retirement budget");
        ledger.resident = next_r + bytes_;
        ledger.temporary = next_t + old;
        resident_ = true;
        if (retired) retired->resident_ = false;
        ledger.sample();
    }
};
}
