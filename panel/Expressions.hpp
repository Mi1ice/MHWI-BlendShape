#pragma once
#include "preview.h"
#include <algorithm>
#include <array>

namespace panel {
struct EyeKey {
    uint32_t part, mesh;
    std::string model, name;

    bool operator==(const EyeKey& other) const {
        return part == other.part && mesh == other.mesh && model == other.model && name == other.name;
    }
};

struct EyeSlot {
    uint64_t handle{};
    std::string model;
    std::vector<std::vector<std::string>> meshes;
    bool incomplete{};
};

struct EyeBinding {
    EyeKey target;
    unsigned eye;
    bool selected = true;
    bool release = false;
    uint64_t resolved{};
    uint32_t index{};
    float applied = -1;
};

struct Expressions {
    std::array<EyeSlot, MHWI_EQUIPMENT_SLOTS> slots;
    std::vector<EyeBinding> bindings;
    std::array<float, 2> weights{};
    uint64_t lastValid{}, nextScan{};
    bool enabled{}, valid{}, retry{};
    HANDLE wake{};

    void notify() const { if (wake) SetEvent(wake); }

    void enable(bool on) {
        if (enabled == on) return;
        enabled = on;
        valid = false;
        lastValid = 0;
        nextScan = 0;
        for (auto& b : bindings) {
            if (b.selected) b.release = !on;
            b.applied = -1;
        }
        notify();
    }

    auto find(const EyeKey& key) {
        return std::find_if(bindings.begin(), bindings.end(), [&](const auto& b) { return b.target == key; });
    }

    void select(const EyeKey& key, unsigned eye, bool on) {
        auto it = find(key);
        if (on) {
            if (it == bindings.end()) bindings.push_back({key, eye});
            else if (!it->selected) {
                it->selected = true;
                it->release = false;
                it->eye = eye;
                it->applied = -1;
            }
        } else if (it != bindings.end() && it->eye == eye) {
            if (enabled || it->release) {
                it->selected = false;
                it->release = true;
                it->applied = -1;
            } else bindings.erase(it);
        }
        notify();
    }

    // Publish a directory only after reading the complete generation.
    void refresh(const EquipmentApi& api, uint64_t now) {
        if (now < nextScan) return;
        nextScan = now + 100;
        Preview reader;
        reader.api = api;
        for (uint32_t part = 0; part < slots.size(); ++part) {
            auto& slot = slots[part];
            MHWI_EquipmentInfo info{};
            if (!api.at(part, &info) || !info.model_path[0]) { slot = {}; continue; }
            if (slot.handle == info.generation) continue;
            EyeSlot next{info.generation, info.model_path, {}};
            for (uint32_t mesh = 0; mesh < info.mesh_count; ++mesh) {
                if (!reader.select(info.generation, mesh)) break;
                next.meshes.push_back(std::move(reader.names));
            }
            if (next.meshes.size() == info.mesh_count) slot = std::move(next);
            else { slot = {}; slot.incomplete = true; }
        }
    }

    bool resolve(EyeBinding& b) const {
        const auto& slot = slots[b.target.part];
        if (!slot.handle || slot.model != b.target.model || b.target.mesh >= slot.meshes.size()) {
            b.resolved = 0;
            return false;
        }
        if (b.resolved == slot.handle) return true;
        const auto& names = slot.meshes[b.target.mesh];
        auto it = std::find(names.begin(), names.end(), b.target.name);
        if (it == names.end()) { b.resolved = 0; return false; }
        b.resolved = slot.handle;
        b.index = static_cast<uint32_t>(it - names.begin());
        b.applied = -1;
        return true;
    }

    bool controls(uint32_t part, const char* model, uint32_t mesh, const std::string& name) const {
        for (const auto& b : bindings)
            if (((enabled && b.selected) || b.release) && b.target.part == part &&
                b.target.mesh == mesh && b.target.name == name && b.target.model == model) return true;
        return false;
    }

    void sample(bool good, bool inconsistent, const std::array<float, 2>& pair, uint64_t now) {
        if (good) {
            weights = pair;
            valid = true;
            lastValid = now;
        } else if (!inconsistent || now - lastValid > 40) {
            valid = false;
        }
    }

    bool needsOutput() const {
        return std::any_of(bindings.begin(), bindings.end(), [&](const auto& b) {
            return (enabled && b.selected) || b.release;
        });
    }

    void apply(const EquipmentApi& api, uint64_t now) {
        retry = false;
        if (!needsOutput()) return;
        refresh(api, now);
        std::vector<MHWI_EquipmentWrite> writes;
        bool changed = false;
        for (auto& b : bindings) {
            if (!(enabled && b.selected) && !b.release) continue;
            if (!resolve(b)) {
                if (!slots[b.target.part].incomplete) b.release = false;
                continue;
            }
            const float value = enabled && b.selected && valid ? weights[b.eye] : 0.f;
            changed |= b.applied != value;
            writes.push_back({b.resolved, b.target.mesh, b.index, value});
        }
        if (changed && api.write(writes.data(), static_cast<uint32_t>(writes.size()), nullptr) != MHWI_GROUP_ACCEPTED) {
            nextScan = 0;
            retry = true;
            return;
        }
        for (auto& b : bindings) {
            if (b.resolved && ((enabled && b.selected) || b.release)) {
                b.applied = enabled && b.selected && valid ? weights[b.eye] : 0.f;
                b.release = false;
            }
        }
        bindings.erase(std::remove_if(bindings.begin(), bindings.end(),
            [](const auto& b) { return !b.selected && !b.release; }), bindings.end());
    }
};
}
