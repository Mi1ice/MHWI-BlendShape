#pragma once
#include "Geometry.hpp"

namespace facial_expression::geometry {

struct EyeRequest { bool left{}, right{}; };

struct EyelidGaps {
    Measurement innerMm, centerMm, outerMm, meanMm;
};

struct EyeMeasurements { EyelidGaps left, right; };

namespace detail {

struct LidPoints {
    Point innerUpper, innerLower, centerUpper, centerLower, outerUpper, outerLower;

    constexpr PointMask Mask() const {
        return Request(innerUpper) | Request(innerLower) | Request(centerUpper) |
               Request(centerLower) | Request(outerUpper) | Request(outerLower);
    }
};

inline constexpr LidPoints leftLid{Point::RimUpper_L_inner, Point::RimLower_L_inner,
                                   Point::LidUpper_L_center, Point::LidLower_L_center,
                                   Point::RimUpper_L_outer, Point::RimLower_L_outer};
inline constexpr LidPoints rightLid{Point::RimUpper_R_inner, Point::RimLower_R_inner,
                                    Point::LidUpper_R_center, Point::LidLower_R_center,
                                    Point::RimUpper_R_outer, Point::RimLower_R_outer};

inline EyelidGaps MeasureLid(const Geometry& points, LidPoints lid) {
    EyelidGaps gaps{};
    gaps.innerMm = VerticalGap(points[lid.innerUpper], points[lid.innerLower]);
    gaps.centerMm = VerticalGap(points[lid.centerUpper], points[lid.centerLower]);
    gaps.outerMm = VerticalGap(points[lid.outerUpper], points[lid.outerLower]);
    // The mean always represents the same three signed head-space projections.
    for (const auto& gap : {gaps.innerMm, gaps.centerMm, gaps.outerMm}) {
        if (gap.status != Status::Valid) {
            gaps.meanMm = gap;
            return gaps;
        }
    }
    const double mean = (gaps.innerMm.value + gaps.centerMm.value + gaps.outerMm.value) / 3;
    gaps.meanMm = std::isfinite(mean) ? Measurement{Status::Valid, 0, mean} : Measurement{Status::Degenerate};
    return gaps;
}

} // namespace detail

inline EyeMeasurements EvaluateEyes(const native::StandardFacePose& pose, EyeRequest request) {
    EyeMeasurements result{};
    PointMask mask = 0;
    if (request.left) mask |= detail::leftLid.Mask();
    if (request.right) mask |= detail::rightLid.Mask();
    if (!mask) return result;
    const auto points = Evaluate(pose, mask);
    if (request.left) result.left = detail::MeasureLid(points, detail::leftLid);
    if (request.right) result.right = detail::MeasureLid(points, detail::rightLid);
    return result;
}

} // namespace facial_expression::geometry
