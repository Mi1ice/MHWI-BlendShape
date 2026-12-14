#pragma once
#include <array>
#include <cstdint>
#include <cstring>

namespace mhwi::equipment {
using Address = std::uintptr_t;
struct Entry {
    Address record;
    int first, second;
    Address player;
    bool registered() const { return first >= 0 || second >= 0; }
};
static_assert(sizeof(Entry) == 24);

// Build 15539686. Scene information only selects a special policy.
enum class Policy { master, ordinary, gallery, switching };
struct Scene {
    Policy policy{};
    Address area{}, top{}, gui{}, event{};
    unsigned depth{};
    uint8_t state{};
    bool operator==(const Scene& b) const {
        return policy == b.policy && area == b.area && top == b.top && gui == b.gui &&
               event == b.event && depth == b.depth && state == b.state;
    }
};
template<class Read> Scene read_scene(Read read, Address base) {
    Scene s;
    Address table{};
    unsigned mode{}, phase{};
    if (!read(base + 0x51c42b8, s.area) || !read(s.area, table) || table != base + 0x33f8078 ||
        !read(s.area + 0x803c, s.depth) || !s.depth || s.depth > 8 ||
        !read(s.area + 0x8048 + 8 * (s.depth - 1), s.top) ||
        !read(s.top, table) || table != base + 0x2f108b0 || !read(s.top + 0x74, mode)) return {};
    if (mode == 24 || mode == 21) return {Policy::switching};
    if (mode != 8 || !read(s.top + 0x90, phase)) return {};
    if (phase == 2) return {Policy::switching};
    uint8_t done{}, gallery{};
    if (phase != 1 || !read(s.top + 0xf0, s.gui) || !read(s.gui, table) || table != base + 0x3487740 ||
        !read(s.gui + 12, s.state) || !(s.state & 0x0e) || !read(s.gui + 0x28f4, done)) return {};
    if (done) return {Policy::switching};
    if (!read(base + 0x500de70, s.event) || !read(s.event, table) || table != base + 0x33f4930 ||
        !read(s.event + 0x4d3, gallery) || gallery > 1) return {};
    s.policy = gallery ? Policy::gallery : Policy::ordinary;
    return s;
}

struct Players {
    Address manager{}, master{};
    std::array<Entry, 24> entries{};
    std::array<uint8_t, 24> states{};
    std::array<unsigned, 24> flags{};
    unsigned count{};
    bool operator==(const Players& b) const {
        return manager == b.manager && master == b.master && count == b.count &&
               !std::memcmp(entries.data(), b.entries.data(), count * sizeof(Entry)) &&
               states == b.states && flags == b.flags;
    }
};

// Keep the original order, including a first match with a null or inactive player.
// Master selection only needs the prefix through that match.
template<class Read> bool discover_players(Read read, Address base, bool preview, Players& out) {
    Address table{};
    if (!read(base + 0x500eca0, out.manager) || !read(out.manager, table) || table != base + 0x33fe5b0 ||
        (!preview && !read(out.manager + 0xae40, out.master))) return false;
    for (unsigned i = 0; i < out.entries.size(); ++i) {
        auto& e = out.entries[i];
        if (!read(out.manager + 0x48 + i * 0x740, e)) return false;
        ++out.count;
        if (!e.registered() || (!preview && e.record != out.master)) continue;
        if (e.player) {
            Address record{};
            if (!read(e.player, table) || table != base + 0x34a6d18 ||
                !read(e.player + 12, out.states[i]) ||
                !read(e.player + 0x12600, record) || record != e.record ||
                (preview && !read(e.player + 0x14, out.flags[i]))) return false;
        }
        if (!preview) break;
    }
    return true;
}

struct Character {
    Scene scene{};
    Address manager{};
    unsigned index{};
    Entry entry{};
    bool operator==(const Character& b) const {
        return scene == b.scene && manager == b.manager && index == b.index &&
               !std::memcmp(&entry, &b.entry, sizeof(Entry));
    }
};
inline Character select_target(const Scene& scene, const Players& players) {
    Character selected{};
    if (scene.policy == Policy::switching) return {};
    for (unsigned i = 0; i < players.count; ++i) {
        const auto& e = players.entries[i];
        if (!e.registered()) continue;
        const bool valid = e.player && (players.states[i] & 0x0e);
        if (scene.policy == Policy::master) {
            if (e.record != players.master) continue;
            return valid ? Character{scene, players.manager, i, e} : Character{};
        }
        if (!e.player) continue;
        for (unsigned j = 0; j < i; ++j) {
            const auto& other = players.entries[j];
            if (other.registered() && other.player &&
                (other.player == e.player || other.record == e.record)) return {};
        }
        if (!valid || !(players.flags[i] & 2)) continue;
        if (selected.entry.player) return {};
        selected = {scene, players.manager, i, e};
    }
    return selected;
}
}
