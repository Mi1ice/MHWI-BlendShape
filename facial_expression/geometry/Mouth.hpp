#pragma once
#include "Geometry.hpp"
#include <algorithm>

namespace facial_expression::geometry {

struct Measurement {
    Status status{};
    uint16_t failedFunction{};
    double value{}; // Read only when Valid. Zero and negative values are meaningful.
};

struct MouthRequest {
    bool toothGap{}, jawPitch{}, centralLipGap{};
};

struct MouthMeasurements {
    Measurement toothGapMm;
    Measurement jawPitchDeg;
    Measurement centralLipGapMm;
};

namespace detail {

inline Measurement VerticalGap(const Sample& upper, const Sample& lower) {
    if (upper.status != Status::Valid) return {upper.status, upper.failedFunction};
    if (lower.status != Status::Valid) return {lower.status, lower.failedFunction};
    const double gap = upper.headMm[1] - lower.headMm[1];
    if (!std::isfinite(gap)) return {Status::Degenerate};
    return {Status::Valid, 0, gap};
}

inline Measurement JawPitch(const native::FacePose& pose) {
    // F372 relative to F373. Only the parent identity is needed, not its transform.
    constexpr auto jaw = *std::ranges::find(bones, 372, &Bone::function);
    constexpr auto parent = bones[jaw.parentSlot];
    static_assert(jaw.function == 372 && parent.function == 373);
    const auto& b = pose.bones[jaw.index];
    if (pose.functions[parent.function] != parent.index || pose.bones[parent.index].function != parent.function)
        return {Status::IdentityMismatch, parent.function};
    if (pose.functions[jaw.function] != jaw.index || b.function != jaw.function || b.parent != parent.index)
        return {Status::IdentityMismatch, jaw.function};
    constexpr uint16_t rotationAndScaleZ = 0x4f;
    if ((b.valid & rotationAndScaleZ) != rotationAndScaleZ || !native::UnitRotation(b.rotation) ||
        !std::isfinite(b.scale[2])) return {Status::Incomplete, jaw.function};
    if (b.scale[2] <= 0) return {Status::Degenerate, jaw.function};

    // atan2(-L[1,2], L[2,2]); positive Sz and squared quaternion length cancel.
    const double x = b.rotation[0], y = b.rotation[1], z = b.rotation[2], w = b.rotation[3];
    const double sine = 2 * (w*x - y*z);
    const double cosine = w*w + z*z - x*x - y*y;
    if (std::hypot(sine, cosine) <= 1.e-12) return {Status::Degenerate, jaw.function};
    return {Status::Valid, 0, std::atan2(sine, cosine) * (180.0 / 3.141592653589793)};
}

} // namespace detail

inline MouthMeasurements EvaluateMouth(const native::StandardFacePose& pose, MouthRequest request) {
    MouthMeasurements result{};
    if (request.jawPitch) result.jawPitchDeg = detail::JawPitch(pose.pose);
    PointMask mask = 0;
    if (request.toothGap) mask |= Request(Point::UpperIncisor) | Request(Point::LowerIncisor);
    if (request.centralLipGap) mask |= Request(Point::LipUpper_C) | Request(Point::LipLower_C);
    if (!mask) return result;

    const auto points = Evaluate(pose, mask);
    if (request.toothGap)
        result.toothGapMm = detail::VerticalGap(points[Point::UpperIncisor], points[Point::LowerIncisor]);
    if (request.centralLipGap)
        result.centralLipGapMm = detail::VerticalGap(points[Point::LipUpper_C], points[Point::LipLower_C]);
    return result;
}

} // namespace facial_expression::geometry
