#pragma once
#include "Appearance.hpp"

namespace blink {
// Evaluated local-Y eyelid records and common G8 clip 10/11 endpoints.
struct Bone { int function; unsigned realIndex, auxIndex; unsigned char parent; float restY; };
inline constexpr Bone bones[] = {
    {321, 19, 18, 15, 0.356328994f},
    {325, 23, 22, 15, -0.8086550236f},
    {334, 33, 33, 29, 0.356328994f},
    {338, 37, 37, 29, -0.8086550236f}
};
inline std::array<float,2> Closure(const std::array<float,4>& y) {
    constexpr float leftOpen = 1.175245892f, leftClosed = 0.03355179284f;
    constexpr float rightOpen = 1.069738313f, rightClosed = -0.2392275584f;
    return {std::clamp((leftOpen - (y[0]-y[1])) / (leftOpen-leftClosed), 0.f, 1.f),
            std::clamp((rightOpen - (y[2]-y[3])) / (rightOpen-rightClosed), 0.f, 1.f)};
}
inline bool RecoverPose(const std::array<float,4>& real,const Correction& correction,std::array<float,4>& canonical) {
    for(size_t i=0;i<real.size();++i) {
        if (!std::isfinite(correction.scale[i]) || std::abs(correction.scale[i])<1.e-6f) return false;
        canonical[i]=correction.reference[i]+(real[i]-correction.reference[i]-correction.offset[i])/correction.scale[i];
        if (!std::isfinite(canonical[i]) || std::abs(canonical[i])>10.f) return false;
    }
    return true;
}
inline bool ConsistentPose(const std::array<float,4>& raw, const std::array<float,4>& real,const Correction& correction) {
    // Eye defaults are identical in the verified male auxiliary and female real model.
    for (size_t i=0;i<raw.size();++i) {
        if (!std::isfinite(raw[i]) || !std::isfinite(real[i]) || std::abs(raw[i])>10.f) return false;
        const float predicted=correction.reference[i]+(raw[i]-correction.reference[i])*correction.scale[i]+correction.offset[i];
        if (!std::isfinite(predicted) || std::abs(predicted-real[i])>1.e-4f) return false;
    }
    return true;
}
}
