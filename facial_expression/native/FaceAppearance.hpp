#pragma once
#include "FacePose.hpp"

namespace facial_expression::native {

struct PoseTrs {
    std::array<float, 4> rotation{};
    std::array<float, 3> scale{}, translation{};
};

inline PoseTrs Trs(const LocalBone& bone) {
    return {bone.rotation, bone.scale, bone.translation};
}

struct MotionCacheBone {
    uint32_t layer{UINT32_MAX};
    unsigned char reserved[12]{};
    std::array<float, 4> rotation{}, translation{}, scale{};
    PoseTrs Trs() const {
        return {rotation, {scale[0], scale[1], scale[2]}, {translation[0], translation[1], translation[2]}};
    }
};
static_assert(sizeof(MotionCacheBone) == 0x40);
using MotionCache = std::array<MotionCacheBone, faceBones>;

struct AppearanceTrace {
    std::array<PoseTrs, faceBones> reference{}, corrected{}, nativeTarget{};
    MotionCache cache{};
    std::array<uint8_t, faceBones> flags{};
    std::array<float, 4> weights{};
    bool hasReference{}, hasCorrection{}, hasBlend{}, activeBlend{}, hasCache{}, lateHead{};
};

struct StandardFacePose {
    FacePose pose;
    std::array<uint8_t, faceBones> chainComplete{};
    std::array<uint64_t, faceBones> cacheSequence{};
};

inline float Blend(float current, float old, float weight) {
    return current + (old - current) * weight;
}

inline std::array<float, 4> BlendRotation(const std::array<float, 4>& current,
                                          const std::array<float, 4>& old, float weight) {
    float dot = 0;
    for (size_t i = 0; i < 4; ++i) dot += current[i] * old[i];
    std::array<float, 4> result{};
    float norm = 0;
    for (size_t i = 0; i < 4; ++i) {
        result[i] = Blend(current[i], dot < 0 ? -old[i] : old[i], weight);
        norm += result[i] * result[i];
    }
    const float inverseLength = 1.f / std::sqrt(norm);
    for (auto& lane : result) lane *= inverseLength;
    return result;
}

inline bool CloselyMatches(float value, float expected, float tolerance = 1.e-5f) {
    return std::isfinite(value) && std::isfinite(expected) && std::abs(value - expected) <= tolerance;
}

inline bool MatchesRotation(const std::array<float, 4>& a, const std::array<float, 4>& b) {
    bool same = true, opposite = true;
    for (size_t i = 0; i < 4; ++i) {
        same = same && CloselyMatches(a[i], b[i]);
        opposite = opposite && CloselyMatches(a[i], -b[i]);
    }
    return same || opposite;
}

inline bool UnitRotation(const std::array<float, 4>& rotation) {
    float norm = 0;
    for (auto lane : rotation) norm += lane * lane;
    return CloselyMatches(norm, 1.f, 1.e-3f);
}

inline bool SameBits(const PoseTrs& a, const PoseTrs& b) {
    return std::memcmp(a.rotation.data(), b.rotation.data(), sizeof(a.rotation)) == 0 &&
        std::memcmp(a.scale.data(), b.scale.data(), sizeof(a.scale)) == 0 &&
        std::memcmp(a.translation.data(), b.translation.data(), sizeof(a.translation)) == 0;
}

class FaceAppearance {
    struct CachePair {
        PoseTrs native, standard;
        uint64_t sequence{};
        uint32_t layer{UINT32_MAX};
        uint16_t valid{};
    };
    FaceIdentity source_{};
    std::array<CachePair, faceBones> pairs_{};

    void Bind(const FaceIdentity& source) {
        if (source == source_) return;
        pairs_ = {};
        source_ = source;
    }

    static void RemoveLinear(const std::array<float, 3>& reference, const std::array<float, 3>& corrected,
                             const std::array<float, 3>& target, const std::array<float, 3>& oldNative,
                             const std::array<float, 3>& oldStandard, const std::array<float, 3>& final,
                             float weight, uint16_t supported, unsigned firstLane, LocalBone& out,
                             std::array<float, 3>& values) {
        for (unsigned axis = 0; axis < 3; ++axis) {
            const auto mask = static_cast<uint16_t>(1u << (firstLane + axis));
            if (!(supported & mask) || !CloselyMatches(corrected[axis], target[axis]) ||
                !std::isfinite(reference[axis])) continue;
            const float predicted = weight ? Blend(target[axis], oldNative[axis], weight) : target[axis];
            if (!CloselyMatches(final[axis], predicted)) continue;
            const float difference = target[axis] - reference[axis];
            const float correction = weight ? Blend(difference, oldNative[axis] - oldStandard[axis], weight) : difference;
            const float inverse = final[axis] - correction;
            const float reconstructed = weight ? Blend(reference[axis], oldStandard[axis], weight) : reference[axis];
            if (!CloselyMatches(inverse, reconstructed)) continue;
            values[axis] = inverse;
            out.valid |= mask;
        }
    }
public:
    // A cache slot is paired only with recorded native data from before this save operation.
    void SavedCache(const FaceFrame& previous, const StandardFacePose& standard,
                    const MotionCache& before, const MotionCache& after) {
        Bind(previous.source);
        for (size_t i = 0; i < faceBones; ++i) {
            auto& pair = pairs_[i];
            const auto native = after[i].Trs();
            const auto standardBone = standard.pose.bones[i].valid;
            const auto normalized = Trs(standard.pose.bones[i]);
            if (after[i].layer >= 4) { pair = {}; continue; }
            const bool changed = before[i].layer != after[i].layer || !SameBits(before[i].Trs(), native);
            const bool matchesPrevious = SameBits(native, Trs(previous.pose.bones[i]));
            if (changed) {
                pair = {};
                if (matchesPrevious)
                    pair = {native, normalized, previous.sequence, after[i].layer, standardBone};
            } else if (pair.valid && matchesPrevious &&
                       (!SameBits(normalized, pair.standard) || pair.valid != standardBone)) {
                // An identical byte sequence may have been written again with different provenance.
                pair = {};
            }
        }
    }

    StandardFacePose Evaluate(const FaceFrame& frame, const AppearanceTrace& trace) {
        Bind(frame.source);
        StandardFacePose result;
        result.pose.functions = frame.pose.functions;
        const float missing = std::numeric_limits<float>::quiet_NaN();
        for (size_t i = 0; i < faceBones; ++i) {
            const auto& in = frame.pose.bones[i];
            auto& out = result.pose.bones[i];
            out.function = in.function;
            out.parent = in.parent;
            out.flags = in.flags;
            out.rotation.fill(missing);
            out.scale.fill(missing);
            out.translation.fill(missing);
            if (!trace.hasReference || !trace.hasCorrection || !trace.hasBlend) continue;
            const bool mayBlend = trace.activeBlend && !(trace.flags[i] & 0x41);
            if (mayBlend && !trace.hasCache) continue;
            const auto& cache = trace.cache[i];
            if (mayBlend && cache.layer >= 4 && cache.layer != UINT32_MAX) continue;
            const float weight = mayBlend && cache.layer < 4 ? trace.weights[cache.layer] : 0.f;
            if (!(weight >= 0.f && weight <= 1.f)) continue;
            const auto native = cache.Trs();
            const auto& pair = pairs_[i];
            const bool paired = pair.sequence && cache.layer == pair.layer && SameBits(pair.native, native);
            const auto supported = static_cast<uint16_t>(in.valid & (weight ? (paired ? pair.valid : 0) : completeTransform));
            if (weight && paired) result.cacheSequence[i] = pair.sequence;
            const auto& reference = trace.reference[i];
            const auto& corrected = trace.corrected[i];
            const auto& target = trace.nativeTarget[i];
            if (in.function == 4 && trace.lateHead) {
                // The late native copy preserves the player's head pose and supplies appearance scale.
                if ((in.valid & 0xF) == 0xF) out.rotation = in.rotation;
                for (unsigned axis = 0; axis < 3; ++axis)
                    if (in.valid & (1u << (7 + axis))) out.translation[axis] = in.translation[axis];
                out.scale = {1.f, 1.f, 1.f};
                out.valid = static_cast<uint16_t>((in.valid & 0x38F) | 0x70);
                continue;
            }
            RemoveLinear(reference.translation, corrected.translation, target.translation, native.translation,
                         pair.standard.translation, in.translation, weight, supported, 7, out, out.translation);
            RemoveLinear(reference.scale, corrected.scale, target.scale, native.scale,
                         pair.standard.scale, in.scale, weight, supported, 4, out, out.scale);
            if ((supported & 0xF) != 0xF || !MatchesRotation(corrected.rotation, target.rotation) ||
                !UnitRotation(reference.rotation)) continue;
            const auto predicted = weight ? BlendRotation(target.rotation, native.rotation, weight) : target.rotation;
            if (!MatchesRotation(in.rotation, predicted)) continue;
            const auto rotation = weight ? BlendRotation(reference.rotation, pair.standard.rotation, weight) : reference.rotation;
            if (!UnitRotation(rotation)) continue;
            out.rotation = rotation;
            out.valid |= 0xF;
        }
        for (size_t i = 0; i < faceBones; ++i) {
            size_t bone = i;
            while (bone != noParent && result.pose.bones[bone].valid == completeTransform)
                bone = result.pose.bones[bone].parent;
            result.chainComplete[i] = bone == noParent;
        }
        return result;
    }
};

}
