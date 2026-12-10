#pragma once
#include "../panel/EquipmentClient.hpp"
#include "mouth/Pose.hpp"
#include "SampleState.hpp"
#include <algorithm>
#include <array>
#include <optional>

namespace facial_expression {
using panel::EquipmentApi;

constexpr unsigned mouthChannel = 2;

struct ExpressionKey {
    uint32_t part, mesh;
    std::string model, name;

    bool operator==(const ExpressionKey& other) const {
        return part == other.part && mesh == other.mesh && model == other.model && name == other.name;
    }
};

struct ExpressionSlot {
    uint64_t handle{}, wear{};
    std::string model;
    std::vector<std::vector<std::string>> meshes;
    bool incomplete{};
};

struct ExpressionBinding {
    ExpressionKey target;
    unsigned channel;
    bool selected = true;
    bool restoring{};
    uint64_t resolved{}, wear{};
    uint32_t index{};
    std::optional<float> original;
    float applied = -1;
};

struct Expressions {
    std::array<ExpressionSlot, MHWI_EQUIPMENT_SLOTS> slots;
    std::vector<ExpressionBinding> bindings;
    std::array<float, 2> weights{};
    mouth::Score mouthScore{};
    uintptr_t eyePlayer{}, mouthPlayer{};
    uint64_t lastValid{}, nextScan{};
    bool enabled{}, valid{}, mouthEnabled{}, mouthValid{};
    SampleState eyeSample{}, mouthSample{};
    HANDLE wake{};

    void notify() const { if (wake) SetEvent(wake); }

    void enable(bool on) {
        if (enabled == on) return;
        enabled = on;
        valid = false;
        eyeSample = SampleState::Unavailable;
        eyePlayer = 0;
        lastValid = 0;
        nextScan = 0;
        if (!on) for (auto& b : bindings)
            if (b.channel != mouthChannel && b.original) b.restoring = true;
        notify();
    }

    void enableMouth(bool on) {
        if (mouthEnabled == on) return;
        mouthEnabled = on;
        mouthValid = false;
        mouthSample = SampleState::Unavailable;
        mouthPlayer = 0;
        nextScan = 0;
        if (!on) for (auto& b : bindings)
            if (b.channel == mouthChannel && b.original) b.restoring = true;
        notify();
    }

    auto find(const ExpressionKey& key) {
        return std::find_if(bindings.begin(), bindings.end(), [&](const auto& b) { return b.target == key; });
    }

    void select(const ExpressionKey& key, unsigned channel, bool on) {
        auto it = find(key);
        if (on) {
            if (it == bindings.end()) bindings.push_back({key, channel});
            else if (!it->selected) {
                it->selected = true;
                it->channel = channel;
            }
        } else if (it != bindings.end() && it->channel == channel) {
            if (it->original) {
                it->selected = false;
                it->restoring = true;
            } else bindings.erase(it);
        }
        notify();
    }

    // Publish a directory only after reading the complete generation.
    void refresh(const EquipmentApi& api, uint64_t now) {
        if (now < nextScan) return;
        nextScan = now + 100;
        for (uint32_t part = 0; part < slots.size(); ++part) {
            auto& slot = slots[part];
            MHWI_EquipmentInfo info{};
            if (!api.at(part, &info) || !info.model_path[0]) { slot = {}; continue; }
            if (slot.handle == info.generation && !slot.incomplete) continue;
            ExpressionSlot next{info.generation, api.wear(info.generation), info.model_path, {}};
            if (!next.wear) { slot = {}; slot.incomplete = true; continue; }
            for (uint32_t mesh = 0; mesh < info.mesh_count; ++mesh) {
                std::vector<std::string> names;
                if (!panel::readEquipmentNames(api, info.generation, mesh, names)) break;
                next.meshes.push_back(std::move(names));
            }
            next.incomplete = next.meshes.size() != info.mesh_count;
            if (next.incomplete) next.meshes.clear();
            slot = std::move(next);
        }
    }

    bool resolve(ExpressionBinding& b) const {
        const auto& slot = slots[b.target.part];
        if (slot.incomplete || !slot.handle || slot.model != b.target.model || b.target.mesh >= slot.meshes.size())
            return false;
        if (b.resolved == slot.handle) return true;
        const auto& names = slot.meshes[b.target.mesh];
        auto it = std::find(names.begin(), names.end(), b.target.name);
        if (it == names.end()) return false;
        b.resolved = slot.handle;
        b.wear = slot.wear;
        b.index = static_cast<uint32_t>(it - names.begin());
        b.applied = -1;
        return true;
    }

    bool channelReady(unsigned channel) const {
        return channel == mouthChannel ? mouthEnabled && mouthValid && mouthPlayer : enabled && valid && eyePlayer;
    }

    bool controls(uint64_t wear, uint32_t mesh, const std::string& name) const {
        return std::any_of(bindings.begin(), bindings.end(), [&](const auto& b) {
            return b.original && b.wear == wear && b.target.mesh == mesh && b.target.name == name;
        });
    }

    bool hasControl() const {
        return std::any_of(bindings.begin(), bindings.end(), [](const auto& b) { return b.original.has_value(); });
    }

    void sample(SampleState sampleState, const std::array<float, 2>& pair, uintptr_t sourcePlayer, uint64_t now) {
        eyeSample = sampleState;
        if (sampleState == SampleState::Valid) {
            weights = pair;
            eyePlayer = sourcePlayer;
            valid = true;
            lastValid = now;
        } else if (sampleState != SampleState::Phase || sourcePlayer != eyePlayer || now - lastValid > 40) {
            valid = false;
        }
    }

    void sampleMouth(SampleState sampleState) {
        mouthSample = sampleState;
        mouthValid = sampleState == SampleState::Valid;
    }

    void apply(const EquipmentApi& api, uint64_t now) {
        if (bindings.empty() || (!enabled && !mouthEnabled && !hasControl())) return;
        refresh(api, now);
        const bool sourceConflict = channelReady(0) && channelReady(mouthChannel) && eyePlayer != mouthPlayer;
        pending.clear();
        bool changed = false;
        for (auto& b : bindings) {
            const auto& slot = slots[b.target.part];
            const bool driving = b.selected && channelReady(b.channel) && !sourceConflict;
            if (b.original && !driving) b.restoring = true;
            // A new selection can be a same-wear reload. Keep the original and resolve the key by name.
            if (b.original && slot.wear && slot.wear != b.wear) {
                release(b);
                changed = true;
            }
            if (!b.original && !driving) continue;
            if (!resolve(b)) {
                changed |= b.resolved != 0;
                b.resolved = 0;
                if (!slot.incomplete) release(b);
                continue;
            }
            float original{};
            if (b.original) original = *b.original;
            else if (!api.weight(b.resolved, b.target.mesh, b.index, &original)) {
                nextScan = 0;
                continue;
            }
            const float value = b.restoring ? original :
                b.channel == mouthChannel ? static_cast<float>(mouthScore.opening) : weights[b.channel];
            changed |= b.restoring || b.applied != value;
            pending.push_back({&b, {b.resolved, b.target.mesh, b.index, value}, original});
        }
        if (changed) submit(api);
        bindings.erase(std::remove_if(bindings.begin(), bindings.end(), [](const auto& b) {
            return !b.selected && !b.original;
        }), bindings.end());
    }

private:
    struct PendingWrite {
        ExpressionBinding* binding;
        MHWI_EquipmentWrite write;
        float original;
    };
    std::vector<PendingWrite> pending;
    std::vector<MHWI_EquipmentWrite> requests;

    static void release(ExpressionBinding& b) {
        b.original.reset();
        b.restoring = false;
        b.applied = -1;
    }

    static void accept(const PendingWrite& entry) {
        auto& b = *entry.binding;
        if (b.restoring) release(b);
        else {
            b.original = entry.original;
            b.applied = entry.write.weight;
        }
    }

    void submit(const EquipmentApi& api) {
        while (!pending.empty()) {
            requests.clear();
            for (const auto& entry : pending) requests.push_back(entry.write);
            uint32_t failedPart = MHWI_EQUIPMENT_SLOTS;
            const int result = api.write(requests.data(), static_cast<uint32_t>(requests.size()), &failedPart);
            if (result == MHWI_GROUP_ACCEPTED) {
                for (const auto& entry : pending) accept(entry);
                return;
            }
            nextScan = 0;
            if (failedPart >= slots.size()) return;
            const auto failed = [&](const auto& entry) { return entry.binding->target.part == failedPart; };
            if (result == MHWI_GROUP_REJECTED && std::count_if(pending.begin(), pending.end(), failed) > 1) {
                for (const auto& entry : pending)
                    if (failed(entry) && api.write(&entry.write, 1, nullptr) == MHWI_GROUP_ACCEPTED) accept(entry);
            }
            const auto firstFailed = std::remove_if(pending.begin(), pending.end(), failed);
            if (firstFailed == pending.end()) return;
            pending.erase(firstFailed, pending.end());
        }
    }
};
}
