#pragma once
#include "../native/FaceAppearance.hpp"
#include "Reference.hpp"
#include <iterator>

namespace facial_expression::geometry {

using PointMask = uint32_t;
constexpr PointMask Request(Point point) { return 1u << static_cast<unsigned>(point); }

using Position = std::array<double, 3>;
struct Transform { double m[3][4]{}; };
enum class Status : uint8_t { NotRequested, Valid, IdentityMismatch, Incomplete, Degenerate };

struct Measurement {
    Status status{};
    uint16_t failedFunction{};
    double value{}; // Read only when Valid. Zero and negative values are meaningful.
};

struct Sample {
    Status status{};
    uint16_t failedFunction{};
    Position headMm{}; // Only Valid carries a position. Character left, up, forward.
};

struct Geometry {
    std::array<Sample, std::size(landmarks)> points{};
    const Sample& operator[](Point point) const { return points[static_cast<size_t>(point)]; }
};

namespace detail {

inline Measurement VerticalGap(const Sample& upper, const Sample& lower) {
    if (upper.status != Status::Valid) return {upper.status, upper.failedFunction};
    if (lower.status != Status::Valid) return {lower.status, lower.failedFunction};
    const double gap = upper.headMm[1] - lower.headMm[1];
    if (!std::isfinite(gap)) return {Status::Degenerate};
    return {Status::Valid, 0, gap};
}

inline Transform Compose(const Transform& a, const double (&b)[3][4]) {
    Transform out;
    for (unsigned r = 0; r < 3; ++r) {
        for (unsigned c = 0; c < 4; ++c)
            for (unsigned k = 0; k < 3; ++k) out.m[r][c] += a.m[r][k] * b[k][c];
        out.m[r][3] += a.m[r][3];
    }
    return out;
}

inline bool Finite(const Transform& t) {
    for (const auto& row : t.m)
        for (double value : row) if (!std::isfinite(value)) return false;
    return true;
}

// Invert only the head skin transform. Ancestor scale can introduce shear.
inline bool HeadCorrection(const Transform& head, Transform& out) {
    const auto skin = Compose(head, headInverseBind);
    const auto& a = skin.m;
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned j = (i + 1) % 3, k = (i + 2) % 3;
        for (unsigned r = 0; r < 3; ++r) {
            const unsigned s = (r + 1) % 3, t = (r + 2) % 3;
            out.m[r][i] = a[j][s] * a[k][t] - a[j][t] * a[k][s];
        }
    }
    double det = 0;
    for (unsigned i = 0; i < 3; ++i) det += a[0][i] * out.m[i][0];
    if (!std::isfinite(det) || det == 0) return false;
    for (auto& row : out.m) {
        row[3] = 0;
        for (unsigned i = 0; i < 3; ++i) {
            row[i] /= det;
            row[3] -= row[i] * a[i][3];
        }
    }
    const auto check = Compose(out, a);
    if (!Finite(out) || !Finite(check)) return false;
    for (unsigned r = 0; r < 3; ++r)
        for (unsigned c = 0; c < 4; ++c)
            if (std::abs(check.m[r][c] - (r == c ? 1.0 : 0.0)) > 1.e-8) return false;
    return true;
}

inline bool Local(const native::LocalBone& b, Transform& result) {
    if (b.valid != native::completeTransform || !native::UnitRotation(b.rotation)) return false;
    const auto& q = b.rotation;
    double x = q[0], y = q[1], z = q[2], w = q[3];
    const double length = std::sqrt(x*x + y*y + z*z + w*w);
    x /= length; y /= length; z /= length; w /= length;
    result = {{{1-2*(y*y+z*z), 2*(x*y-w*z), 2*(x*z+w*y), b.translation[0]},
               {2*(x*y+w*z), 1-2*(x*x+z*z), 2*(y*z-w*x), b.translation[1]},
               {2*(x*z-w*y), 2*(y*z+w*x), 1-2*(x*x+y*y), b.translation[2]}}};
    for (auto& row : result.m)
        for (unsigned i = 0; i < 3; ++i) row[i] *= b.scale[i];
    return Finite(result);
}

struct BoneResult {
    Status status{};
    uint16_t failedFunction{};
    Transform model{};
};

inline BoneResult EvaluateBone(const native::StandardFacePose& input, Bone bone, const BoneResult* parent) {
    const auto& b = input.pose.bones[bone.index];
    const auto expected = parent ? bones[bone.parentSlot].index : native::noParent;
    if (input.pose.functions[bone.function] != bone.index || b.function != bone.function || b.parent != expected)
        return {Status::IdentityMismatch, bone.function};
    if (parent && parent->status != Status::Valid) return {parent->status, parent->failedFunction};
    Transform local;
    if (!input.chainComplete[bone.index] || !Local(b, local)) return {Status::Incomplete, bone.function};
    // Standard MOD3 reference geometry uses full scale inheritance, independent of native worker flags.
    const auto model = parent ? Compose(parent->model, local.m) : local;
    if (!Finite(model)) return {Status::Degenerate, bone.function};
    return {Status::Valid, 0, model};
}

inline double Apply(const double (&row)[4], const double* p) {
    return row[0]*p[0] + row[1]*p[1] + row[2]*p[2] + row[3];
}

struct Work {
    std::array<BoneResult, std::size(bones)> transforms{};
    unsigned boneCount{}, pointCount{}, influenceCount{};
};

inline Geometry Compute(const native::StandardFacePose& pose, PointMask request, Work& work) {
    Geometry result;
    uint64_t required = 0;
    for (size_t i = 0; i < std::size(landmarks); ++i)
        if (request & (1u << i)) required |= landmarks[i].chain;
    if (!required) return result;

    auto& transforms = work.transforms;
    for (size_t i = 0; i < std::size(bones); ++i) {
        if (!(required & (1ULL << i))) continue;
        const auto& bone = bones[i];
        const auto* parent = bone.parentSlot == native::noParent ? nullptr : &transforms[bone.parentSlot];
        transforms[i] = EvaluateBone(pose, bone, parent);
        ++work.boneCount;
    }
    Transform correction;
    const auto& head = transforms[headSlot];
    const bool corrected = head.status == Status::Valid && HeadCorrection(head.model, correction);
    for (size_t i = 0; i < std::size(landmarks); ++i) {
        if (!(request & (1u << i))) continue;
        auto& sample = result.points[i];
        if (!corrected) {
            sample = head.status == Status::Valid ? Sample{Status::Degenerate, bones[headSlot].function}
                                                 : Sample{head.status, head.failedFunction};
            continue;
        }
        const auto& point = landmarks[i];
        Position p{};
        sample.status = Status::Valid;
        ++work.pointCount;
        for (unsigned j = 0; j < point.count; ++j) {
            const auto& inf = influences[point.first + j];
            const auto& bone = transforms[inf.slot];
            if (bone.status != Status::Valid) {
                sample = {bone.status, bone.failedFunction};
                break;
            }
            for (unsigned r = 0; r < 3; ++r)
                p[r] += inf.weight * Apply(bone.model.m[r], inf.position);
            ++work.influenceCount;
        }
        if (sample.status != Status::Valid) continue;
        for (unsigned r = 0; r < 3; ++r) {
            sample.headMm[r] = 10 * Apply(correction.m[r], p.data());
            if (!std::isfinite(sample.headMm[r])) {
                sample = {Status::Degenerate};
                break;
            }
        }
    }
    return result;
}

} // namespace detail

// Caller admits the sample and selects the verified f_face000 reference before calling.
inline Geometry Evaluate(const native::StandardFacePose& pose, PointMask request) {
    detail::Work work;
    return detail::Compute(pose, request, work);
}

} // namespace facial_expression::geometry
