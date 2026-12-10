#pragma once
#include "Calibration.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

namespace mouth {
using Pose = std::array<std::array<float, 12>, std::size(bones)>;
struct Score { double tooth, pitch, gap, jaw, lips, opening; };
struct Transform { double m[3][4]{}; };

inline bool localTransform(const std::array<float, 12>& pose, Transform& out) {
    for (auto i : {0, 1, 2, 3, 4, 5, 6, 8, 9, 10}) if (!std::isfinite(pose[i])) return false;
    if (std::min({pose[4], pose[5], pose[6]}) <= 0) return false;
    double x = pose[0], y = pose[1], z = pose[2], w = pose[3];
    const double norm = std::sqrt(x*x + y*y + z*z + w*w);
    if (std::abs(norm - 1) > .002) return false;
    x /= norm; y /= norm; z /= norm; w /= norm;
    out = {{{1-2*(y*y+z*z), 2*(x*y-w*z), 2*(x*z+w*y), pose[8]},
            {2*(x*y+w*z), 1-2*(x*x+z*z), 2*(y*z-w*x), pose[9]},
            {2*(x*z-w*y), 2*(y*z+w*x), 1-2*(x*x+y*y), pose[10]}}};
    for (auto& row : out.m) for (unsigned i = 0; i < 3; ++i) row[i] *= pose[4+i];
    return true;
}

inline bool measure(const Pose& pose, Score& out, double toothRest = closedTooth, double pitchRest = closedPitch) {
    std::array<Transform, std::size(bones)+1> body{};
    for (unsigned i = 0; i < 3; ++i) std::copy_n(head[i], 4, body[0].m[i]);
    double pitch{};
    for (size_t i = 0; i < pose.size(); ++i) {
        Transform local;
        if (!localTransform(pose[i], local)) return false;
        if (i + 1 == jawSlot) pitch = std::atan2(-local.m[1][2], local.m[2][2]) * (180.0 / 3.141592653589793);
        const auto& parent = body[bones[i].parentSlot];
        for (unsigned r = 0; r < 3; ++r) {
            auto& row = body[i+1].m[r];
            for (unsigned c = 0; c < 4; ++c)
                for (unsigned k = 0; k < 3; ++k) row[c] += parent.m[r][k] * local.m[k][c];
            row[3] += parent.m[r][3];
        }
    }
    std::array<double,4> vertical{};
    for (const auto& point : points) {
        const auto& row = body[point.boneSlot].m[1];
        vertical[point.landmark] += point.weight *
            (row[0]*point.xyz[0] + row[1]*point.xyz[1] + row[2]*point.xyz[2] + row[3]);
    }
    const auto normalize = [](double value, double low, double high) { return std::clamp((value-low)/(high-low), 0., 1.); };
    const double tooth = (vertical[0] - vertical[1]) * 10;
    const double gap = (vertical[2] - vertical[3]) * 10;
    const double jaw = std::min(normalize(tooth - toothRest, toothMin, toothMax),
                                normalize(pitch - pitchRest, pitchMin, pitchMax));
    const double lip = normalize(gap, lipMin, lipMax);
    out = {tooth, pitch, gap, jaw, lip, std::min(jaw, lip)};
    return true;
}
}
