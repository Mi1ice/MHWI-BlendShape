#pragma once
#include "ConfigFiles.hpp"
#include <array>
#include <set>

namespace panel::config {
using Tick = uint64_t;
constexpr Tick never = UINT64_MAX;
constexpr DWORD idleMs = 250, reconnectMs = 1000, mergeMs = 300;
constexpr size_t maxPending = 12;

struct Attempt {
    Error error{};
    unsigned retries{};
    Tick due{};

    void finish(Error result, Tick now) {
        error = result;
        due = never;
        if (error == Error::Io && retries < 3) due = now + (1000ull << retries++);
    }
};

struct Identity {
    File file;
    uint64_t target{}, wear{}, generation{};
    bool operator==(const Identity&) const = default;
};

struct Loaded {
    Document value;
    Attempt read;
    bool ready() const { return read.due == never && read.error == Error::None; }
};

struct Directory {
    std::set<Key> available, controlled;
    std::set<uint32_t> uncertain;
    bool stale{};
};

struct Slot : Loaded {
    Identity id;
    bool present{};
    // Model-space keys only. A selection index never survives a reload.
    std::set<Key> established;
    std::set<uint32_t> uncertain;
    std::string warning;
    bool changed{};

    bool waiting(const Key& key) const {
        return !ready() || (value.equipment.manual.contains(key) &&
            (uncertain.contains(key.first) || !established.contains(key)));
    }
    Tick retryAt{never};
    std::optional<bool> authorized;
};

struct Pending {
    Bytes original;
    std::string bytes;
    uint64_t firstVersion{};
    uint64_t version{};
    Attempt write;
};

// The worker is the sole writer. Only diagnostics cross into View.
class Configuration {
    Loaded global;
    std::array<Slot, MHWI_EQUIPMENT_SLOTS> slots{};
    std::optional<MHWI_CharacterSnapshot> selection;
    std::map<File, Pending> pending;
    uint64_t version{};
    bool rescan{};

    template<class Release>
    void select(const MHWI_CharacterSnapshot& current, Release& release) {
        selection = current;
        for (uint32_t part = 0; part < slots.size(); ++part) {
            auto& slot = slots[part];
            const auto& info = current.equipment[part];
            const auto wear = current.wear[part];
            const auto length = strnlen_s(info.model_path, sizeof(info.model_path));
            const bool present = wear && info.generation && length && length < sizeof(info.model_path);
            const bool replaced = slot.id.target != current.target_id ||
                (present && (slot.id.wear != wear || slot.id.file.model != info.model_path));
            if (slot.present && (replaced || !present)) {
                release(slot.id);
                prioritize(slot.id.file);
            }
            if (replaced && slot.id.wear) slot = {};
            if (present && (!slot.present || slot.id.generation != info.generation)) {
                slot.id = {{part, info.model_path}, current.target_id, wear, info.generation};
                slot.changed = true;
            }
            slot.present = present;
        }
    }

    template<class Execute>
    Error commit(const File& file, Loaded& loaded, Document next, Tick due, Execute execute) {
        if (!loaded.ready()) return Error::Unavailable;
        Pending candidate;
        const auto error = encode(file, next, candidate.bytes);
        if (error != Error::None) return error;
        if (pending.size() == maxPending && !pending.contains(file)) return Error::Capacity;
        candidate.original = loaded.value.original;
        candidate.write.due = due;
        auto [it, inserted] = pending.try_emplace(file);
        // Reserve the complete serialized replacement and its map node before execution.
        const auto result = execute();
        if (result != Error::None) {
            if (inserted) pending.erase(it);
            return result;
        }
        candidate.version = ++version;
        candidate.firstVersion = inserted ? candidate.version : it->second.firstVersion;
        it->second = std::move(candidate);
        next.original = std::move(loaded.value.original);
        loaded.value = std::move(next);
        return Error::None;
    }

public:
    const auto& unsaved() const { return pending; }
    const auto& snapshot() const { return selection; }
    bool automatic() const { return global.ready() && global.value.automatic; }
    Error preferenceError() const { return global.read.error; }
    const Slot* current(uint32_t part) const {
        return selection && part < slots.size() && slots[part].present ? &slots[part] : nullptr;
    }

    template<class Execute>
    Error edit(const Identity& id, Equipment next, Tick now, bool final, Execute execute) {
        const auto* active = current(id.file.part);
        if (!active || active->id != id) return Error::Stale;
        auto& slot = slots[id.file.part];
        if (!slot.ready()) return Error::Unavailable;
        for (const auto& [key, value] : slot.value.equipment.manual) {
            const auto it = next.manual.find(key);
            if ((it == next.manual.end() || it->second != value) && !slot.established.contains(key))
                return Error::Unavailable;
        }
        auto established = slot.established;
        for (const auto& [key, value] : next.manual)
            if (!slot.value.equipment.manual.contains(key)) established.insert(key);
        const bool refresh = slot.value.equipment.bindings != next.bindings;
        const auto result = commit(id.file, slot, {std::move(next)}, final ? now : now + mergeMs, execute);
        if (result == Error::None) {
            slot.established = std::move(established);
            slot.changed = slot.changed || refresh;
        }
        return result;
    }

    template<class Execute>
    Error setAutomatic(bool enabled, Tick now, Execute execute) {
        return commit(preferences, global, {{}, enabled}, now, execute);
    }

    void prioritize(const File& file) {
        const auto it = pending.find(file);
        if (it != pending.end() && it->second.write.error == Error::None) it->second.write.due = 0;
    }
    void retry(const File& file) {
        const auto it = pending.find(file);
        if (it != pending.end()) it->second.write = {};
    }

    void acknowledge(const File& file, const Pending& sent, Error error, Tick now) {
        const auto it = pending.find(file);
        if (it == pending.end()) return;
        auto& latest = it->second;
        // The same disk bytes can recur after intervening saves. Only accept
        // receipts from the still-unconfirmed edits for this path.
        if (sent.version < latest.firstVersion || sent.version > latest.version) return;
        if (error == Error::None) {
            if (latest.original != sent.original) return;
            auto& loaded = file == preferences ? global : static_cast<Loaded&>(slots[file.part]);
            if (file == preferences || slots[file.part].id.file == file) loaded.value.original = sent.bytes;
            if (latest.version == sent.version) pending.erase(it);
            else {
                latest.original = sent.bytes;
                latest.firstVersion = sent.version + 1;
            }
        } else if (latest.version == sent.version) latest.write.finish(error, now);
    }

    template<class Storage>
    void flush(Storage& files, Tick now) {
        auto save = [&](const File& file, const Pending& item) {
            if (item.write.due > now) return;
            const auto sent = item;
            const auto error = files.save(file, sent.original, sent.bytes);
            acknowledge(file, sent, error, now);
        };
        if (auto it = pending.find(preferences); it != pending.end()) save(preferences, it->second);
        for (auto it = pending.begin(); it != pending.end();) {
            const auto& [file, item] = *it++;
            if (file != preferences) save(file, item);
        }
    }

    // Read changed slots in one batch, then validate against one fresh snapshot.
    // A failed call leaves the SDK output untouched, so never reuse its buffer.
    template<class Storage, class Snapshot, class Release>
    void discover(Storage& files, Tick now, Snapshot snapshotFn, Release release) {
        rescan = false;
        if (global.read.due <= now)
            global.read.finish(files.load(preferences, global.value), now);
        auto refresh = [&] {
            MHWI_CharacterSnapshot next{};
            if (!snapshotFn(&next) || !next.target_id || !next.player_address) {
                selection.reset();
                return false;
            }
            select(next, release);
            return true;
        };
        if (!refresh()) return;
        struct Read { Identity id; Document value; Error error; };
        std::vector<Read> reads;
        bool decoded = false;
        for (auto& slot : slots) {
            if (!slot.present || slot.read.due > now) continue;
            const auto& file = slot.id.file;
            const auto it = pending.find(file);
            if (it != pending.end()) {
                decoded = true;
                slot.read.finish(decode(file, it->second.bytes, slot.value), now);
                slot.value.original = it->second.original;
                continue;
            }
            auto& read = reads.emplace_back();
            read.id = slot.id;
            read.error = files.load(file, read.value);
        }
        if ((reads.empty() && !decoded) || !refresh()) return;
        for (auto& read : reads) {
            auto& slot = slots[read.id.file.part];
            if (!slot.present || slot.id != read.id) continue;
            slot.read.finish(read.error, now);
            if (slot.ready()) slot.value = std::move(read.value);
        }
        for (const auto& slot : slots)
            if (slot.present && slot.read.due <= now) rescan = true;
    }

    template<class Snapshot>
    void recheck(Snapshot snapshotFn) {
        MHWI_CharacterSnapshot live{};
        if (!snapshotFn(&live) || !live.target_id || !live.player_address) {
            selection.reset();
            return;
        }
        auto release = [](const Identity&) {};
        select(live, release);
        for (const auto& slot : slots)
            if (slot.present && slot.read.due == 0) rescan = true;
    }

    void invalidate() {
        selection.reset();
        rescan = true;
    }

    template<class Consumer>
    void apply(Consumer& consumer, Tick now) {
        consumer.begin(selection);
        if (!selection) return;
        for (auto& slot : slots) {
            if (!slot.present || !slot.ready()) continue;
            const auto& data = slot.value.equipment;
            const bool allowed = automatic();
            if (!slot.changed && slot.retryAt > now && slot.authorized == allowed) continue;
            if (slot.changed) consumer.visibility(slot.id, data.hideFaceHair);
            slot.changed = false;
            slot.authorized = allowed;
            slot.retryAt = never;
            slot.warning.clear();
            slot.uncertain.clear();
            auto keys = consumer.resolve(slot.id, data);
            auto stale = [&] {
                slot.changed = true;
                invalidate();
                consumer.begin(selection);
            };
            if (keys.stale) { stale(); return; }
            slot.uncertain = std::move(keys.uncertain);
            // Only a complete catalogue proves absence. Preserve migrated requests
            // across transient failures, but keep those rows locked until rechecked.
            std::erase_if(slot.established, [&](const Key& key) {
                return !slot.uncertain.contains(key.first) && !keys.available.contains(key);
            });
            std::map<uint32_t, std::map<Key, float>> groups;
            bool missing{}, locked{}, rejected{};
            for (const auto& [key, value] : data.manual) {
                if (slot.uncertain.contains(key.first)) continue;
                if (!keys.available.contains(key)) missing = true;
                else if (!slot.established.contains(key)) {
                    if (keys.controlled.contains(key)) locked = true;
                    else groups[key.first].emplace(key, value);
                }
            }
            for (const auto& [mesh, group] : groups) {
                const auto result = consumer.baseline(slot.id, mesh, group);
                if (result == Error::Stale) { stale(); return; }
                if (result != Error::None) rejected = true;
                else for (const auto& item : group) slot.established.insert(item.first);
            }
            if (rejected || locked || !slot.uncertain.empty()) slot.retryAt = now + idleMs;
            if (rejected) slot.warning += "手动基线写入被拒，等待重试。";
            if (locked) slot.warning += "等待自动控制或原值恢复结束。";
            if (!slot.uncertain.empty()) slot.warning += "部分网格查询失败，等待重查。";
            if (missing) slot.warning += "部分手动目标缺失或不唯一，已保留配置。";
            std::map<Key, Rule> eligible;
            if (allowed) for (const auto& [key, rule] : data.bindings)
                if (keys.available.contains(key) && (!data.manual.contains(key) || slot.established.contains(key)))
                    eligible.emplace(key, rule);
            consumer.authorize(slot.id, eligible);
        }
    }

    std::string diagnostic() const {
        if (global.read.error != Error::None)
            return std::string("全局偏好异常，暂停配置授权。") + message(global.read.error);
        if (!selection) return "角色快照暂不可用，等待恢复。";
        for (const auto& slot : slots)
            if (slot.present && slot.read.error != Error::None)
                return slot.id.file.model + "  " + message(slot.read.error);
        for (const auto& [file, item] : pending)
            if (item.write.error != Error::None)
                return (file == preferences ? "全局偏好" : file.model) + " 未保存。" + message(item.write.error);
        for (const auto& slot : slots)
            if (slot.present && !slot.warning.empty()) return slot.id.file.model + "  " + slot.warning;
        return {};
    }

    DWORD delay(Tick now, bool active, Tick restore = never) const {
        if (rescan) return 0;
        Tick next = std::min(restore, now + (active ? 8 : idleMs));
        next = std::min(next, global.read.due);
        if (selection) for (const auto& slot : slots)
            if (slot.present) next = std::min({next, slot.read.due, slot.retryAt});
        for (const auto& item : pending) next = std::min(next, item.second.write.due);
        return next > now ? static_cast<DWORD>(next - now) : 0;
    }
};
}
