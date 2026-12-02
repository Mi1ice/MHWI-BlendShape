#pragma once
#include "equipment_shape_file.h"
#include <span>
#include <memory>
#include <mutex>
#include <algorithm>
#include <climits>
#include <atomic>

namespace b0 {
using Bytes = std::vector<unsigned char>;
using Id = uint64_t; // zero is never issued
using Weights = std::vector<float>;
struct Revision {
    Id model, author;
    bool operator==(const Revision&) const = default;
};
struct Ticket {
    Id serial{};
    Revision revision{};
    bool operator==(const Ticket&) const = default;
};
inline Id advance(Id& serial) {
    if (serial == UINT64_MAX) throw std::overflow_error("identity exhausted");
    return ++serial;
}
// A ticket is process-local and cannot collide across session reconstruction.
inline Id nextContentId() {
    static std::atomic<Id> issued{0};
    Id prior=issued.load();
    for(;;) {
        if(prior==UINT64_MAX) throw std::overflow_error("content identity exhausted");
        if(issued.compare_exchange_weak(prior,prior+1)) return prior+1;
    }
}

struct Asset {
    mhwi::equipment::Submesh mesh;
    std::shared_ptr<const Bytes> base;
    bool fill(const Weights& values, unsigned char* destination) const {
        const auto& g = mesh.geometry;
        if (!base || values.size()!=mesh.keys.size() || g.stride<12 || g.vertex_data_offset_bytes>base->size() ||
            uint64_t(g.vertices)*g.stride>base->size()-g.vertex_data_offset_bytes) return false;
        std::memcpy(destination, base->data(), base->size());
        auto* record = destination + g.vertex_data_offset_bytes;
        const auto stride = g.stride;
        const auto source = std::span(*base).subspan(g.vertex_data_offset_bytes, size_t(stride)*g.vertices);
        const auto& keys = mesh.keys;
#include "position_overlay.inc"
    }
};

// One immutable asset per session. Tickets may be copied; forget explicitly
// closes the logical demand for all copies. Physical leases survive forget.
class Catalog {
public:
    static constexpr size_t capacity = 8;
    struct Snapshot { Ticket ticket; Weights weights; std::shared_ptr<const Asset> input; };
    Catalog(std::shared_ptr<const Asset> a, Revision r) : current(r), input(std::move(a)) {}
    Ticket freeze(Revision caller, Weights w) {
        std::lock_guard lock(m);
        if (caller!=current) throw std::runtime_error("stale_revision");
        if (!input) throw std::runtime_error("input_not_paired");
        for (auto v:w) if (!std::isfinite(v) || v<0 || v>1) throw std::runtime_error("weight_range");
        for (auto& s:snapshots) if (!s) {
            Ticket t{nextContentId(),current};
            s = Snapshot{t,w,input};
            return t;
        }
        throw std::runtime_error("snapshot_capacity");
    }
    Snapshot resolve(Ticket t) const {
        std::lock_guard lock(m);
        if (t.revision!=current) throw std::runtime_error("stale_revision");
        for (const auto& s:snapshots) if (s && s->ticket==t) return *s;
        throw std::runtime_error("expired_ticket");
    }
    bool forget(Ticket t) {
        std::lock_guard lock(m);
        for (auto& s:snapshots) if (s && s->ticket==t) { s.reset(); return true; }
        return false;
    }
    void invalidate(bool modelChanged) {
        std::lock_guard lock(m);
        advance(modelChanged ? current.model : current.author);
        snapshots = {};
        input.reset();
    }
    void bind(Revision r,std::shared_ptr<const Asset> paired) {
        std::lock_guard lock(m);
        if(r!=current || input || !paired) throw std::runtime_error("invalid_rebind");
        input=std::move(paired);
    }
private:
    std::shared_ptr<const Asset> input;
    Revision current{1,1};
    std::array<std::optional<Snapshot>,capacity> snapshots{};
    mutable std::mutex m;
};
}
