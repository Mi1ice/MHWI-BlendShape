#pragma once
#include "../panel/EquipmentClient.hpp"
#include "mouth/Pose.hpp"
#include "TargetEligibility.hpp"
#include "SampleState.hpp"
#include <algorithm>
#include <array>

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
    uint64_t handle{};
    std::string model;
    std::vector<std::vector<std::string>> meshes;
};

struct ExpressionBinding {
    ExpressionKey target;
    unsigned channel;
    uint64_t resolved{};
    uint32_t index{};
    float applied = -1;
};

struct Expressions {
    std::array<ExpressionSlot, MHWI_EQUIPMENT_SLOTS> slots;
    std::vector<ExpressionBinding> bindings;
    std::array<float, 2> weights{};
    mouth::Score mouthScore{};
    uintptr_t eyePlayer{}, mouthPlayer{};
    uint64_t lastValid{}, nextScan{};
    bool enabled{}, valid{}, mouthEnabled{}, mouthValid{}, submitted{};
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
        notify();
    }

    void enableMouth(bool on) {
        if (mouthEnabled == on) return;
        mouthEnabled = on;
        mouthValid = false;
        mouthSample = SampleState::Unavailable;
        mouthPlayer = 0;
        nextScan = 0;
        notify();
    }

    auto find(const ExpressionKey& key) {
        return std::find_if(bindings.begin(), bindings.end(), [&](const auto& b) { return b.target == key; });
    }

    void select(const ExpressionKey& key, unsigned channel, bool on) {
        auto it = find(key);
        if (on) {
            if (it != bindings.end()) return;
            if (channel == mouthChannel)
                bindings.erase(std::remove_if(bindings.begin(), bindings.end(), [](const auto& b) {
                    return b.channel == mouthChannel;
                }), bindings.end());
            bindings.push_back({key, channel});
        } else if (it != bindings.end() && it->channel == channel) bindings.erase(it);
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
            if (slot.handle == info.generation) continue;
            ExpressionSlot next{info.generation, info.model_path, {}};
            for (uint32_t mesh = 0; mesh < info.mesh_count; ++mesh) {
                std::vector<std::string> names;
                if (!panel::readEquipmentNames(api, info.generation, mesh, names)) break;
                next.meshes.push_back(std::move(names));
            }
            if (next.meshes.size() == info.mesh_count) slot = std::move(next);
            else slot = {};
        }
    }

    bool resolve(ExpressionBinding& b) const {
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

    bool channelReady(unsigned channel) const {
        return channel == mouthChannel ? mouthEnabled && mouthValid : enabled && valid;
    }

    bool controlledWeight(uint64_t handle, uint32_t mesh, uint32_t key, float& value) const {
        for (const auto& b : bindings) {
            if (!channelReady(b.channel) || b.applied < 0 || b.resolved != handle || b.target.mesh != mesh || b.index != key)
                continue;
            value = b.applied;
            return true;
        }
        return false;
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
        const auto eye = channelReady(0) ? eyePlayer : 0;
        const auto mouth = channelReady(mouthChannel) ? mouthPlayer : 0;
        const auto sourcePlayer = eye && mouth && eye != mouth ? 0 : (eye ? eye : mouth);
        requests.clear();
        candidates.clear();
        for (auto& b : bindings) b.applied = -1;
        uint64_t evidenceId = 0;
        if (api.evidence && api.overrideWeights && sourcePlayer && !bindings.empty()) {
            refresh(api, now);
            const auto& slot = slots[MHWI_HEAD];
            MHWI_MeshEvidence evidence{};
            const bool hasTarget = slot.model == auditedModel && std::any_of(bindings.begin(), bindings.end(), [&](const auto& b) {
                return channelReady(b.channel) && b.target.part == MHWI_HEAD && b.target.model == auditedModel &&
                    b.target.mesh == auditedMesh;
            });
            if (hasTarget && api.evidence(slot.handle, auditedMesh, &evidence) && eligible(evidence))
                evidenceId = evidence.id;
            for (auto& b : bindings) {
                if (!evidenceId || b.target.part != MHWI_HEAD || b.target.mesh != auditedMesh ||
                    !channelReady(b.channel) || !resolve(b)) continue;
                const float value = b.channel == mouthChannel ? static_cast<float>(mouthScore.opening) : weights[b.channel];
                requests.push_back({b.resolved, b.target.mesh, b.index, value});
                candidates.push_back(&b);
            }
        }
        if (requests.empty() && !submitted) return;
        accepted.resize(requests.size());
        if (!api.overrideWeights ||
            !api.overrideWeights(evidenceId, sourcePlayer, requests.data(), static_cast<uint32_t>(requests.size()), accepted.data()))
            return;
        submitted = false;
        for (size_t i = 0; i < accepted.size(); ++i) if (accepted[i]) {
            candidates[i]->applied = requests[i].weight;
            submitted = true;
        }
    }

private:
    std::vector<MHWI_EquipmentWrite> requests;
    std::vector<ExpressionBinding*> candidates;
    std::vector<uint8_t> accepted;
};
}
