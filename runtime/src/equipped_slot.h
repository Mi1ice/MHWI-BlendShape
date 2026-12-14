#pragma once
#include "../include/equipment_slots.h"
#include "equipment_model_path.h"
#include "character_selection.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace mhwi::equipment {
struct EquippedSlotSnapshot {
    Address player{}, model{}, records{}, source{}, target_id{}, owner{};
    unsigned count{};
    std::array<char, 80> path{};
    bool operator==(const EquippedSlotSnapshot& b) const {
        return player == b.player && owner == b.owner && model == b.model && records == b.records &&
               source == b.source && target_id == b.target_id && count == b.count && path == b.path;
    }
};

template<class Read> EquippedSlotSnapshot read_equipped_slot(Read read, Address base, const Character& target,
                                                            uint64_t target_id, unsigned part) {
    constexpr Address owner_offsets[MHWI_EQUIPMENT_SLOTS] = {0, 0x170, 0x1f0, 0x70, 0x270};
    if (part >= MHWI_EQUIPMENT_SLOTS || !target.entry.player) return {};
    EquippedSlotSnapshot snapshot{};
    snapshot.target_id = target_id;
    snapshot.player = target.entry.player;
    Address table{};
    Address bridge{}, backlink{}, cached_model{};
    unsigned char flags{};
    if (!read(snapshot.player, table) || table != base + 0x34a6d18 ||
        !read(snapshot.player + 0xc, flags) || !(flags & 0xe) ||
        !read(snapshot.player + 0x126c8, bridge) || !read(bridge, table) || table != base + 0x324a830 ||
        !read(bridge + 0x60, backlink) || backlink != snapshot.player ||
        !read(bridge + 0xf0, backlink) || backlink != snapshot.player) return {};
    snapshot.owner = snapshot.player;
    if (part) {
        if (!read(bridge + owner_offsets[part], snapshot.owner) || !read(snapshot.owner, table) ||
            table != base + 0x34a7560) return {};
    } else if (!read(bridge + 0x480, cached_model)) return {};
    if (!read(snapshot.owner + 0x2a0, snapshot.model) || (!part && snapshot.model != cached_model) ||
        !read(snapshot.model, table) || table != base + 0x3507a18 ||
        !read(snapshot.model + 0xc, snapshot.path) || !snapshot.path[0] ||
        !read(snapshot.model + 0xc8, snapshot.records) || !snapshot.records ||
        !read(snapshot.model + 0xd0, snapshot.count) || snapshot.count > UINT16_MAX ||
        !read(snapshot.model + 0x110, snapshot.source) || !snapshot.source) return {};
    auto end = std::find(snapshot.path.begin(), snapshot.path.end(), '\0');
    if (end == snapshot.path.end()) return {};
    std::fill(end, snapshot.path.end(), '\0');
    return snapshot;
}

// Snapshot paths have at most 79 bytes; the normalized result may append ".mod3".
struct WearModelPath {
    std::array<char, 86> bytes{};
    std::string_view view() const noexcept { return bytes.data(); }
};
inline WearModelPath wear_model_path(const EquippedSlotSnapshot& snapshot) noexcept {
    WearModelPath path{};
    size_t length = 0;
    for (char ch : snapshot.path) {
        if (!ch) break;
        path.bytes[length++] = normalized_path_char(ch);
    }
    if (length < 5 || std::memcmp(path.bytes.data()+length-5, ".mod3", 5))
        std::memcpy(path.bytes.data()+length, ".mod3", 5);
    return path;
}
inline std::string model_path(const EquippedSlotSnapshot& snapshot) {
    return std::string(wear_model_path(snapshot).view());
}

struct EquippedSlotCatalogue {
    EquippedSlotSnapshot snapshot{};
    uint64_t generation{};
    std::vector<unsigned> records;
    template<class Read> bool refresh(Read read, Address base, const Character& target,
                                      uint64_t target_id, unsigned part) try {
        auto next = read_equipped_slot(read, base, target, target_id, part);
        if (next == snapshot) return false;
        std::vector<unsigned> lod0;
        for (unsigned i = 0; i < next.count; ++i) {
            uint16_t mask{};
            if (!read(next.records + i * 80 + 8, mask)) { next = {}; break; }
            if (mask & 1) lod0.push_back(i);
        }
        if (next.player && !(read_equipped_slot(read, base, target, target_id, part) == next)) next = {};
        if (!next.player) lod0.clear();
        if (next == snapshot) return false;
        snapshot = next;
        records.swap(lod0);
        ++generation;
        return true;
    } catch (const std::bad_alloc&) {
        // The observed wear changed but its record list could not be prepared.
        if (!snapshot.player) return false;
        snapshot = {};
        records.clear();
        ++generation;
        return true;
    }
};
}
