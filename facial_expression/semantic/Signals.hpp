#pragma once
#include "../geometry/Eyes.hpp"
#include "../geometry/Mouth.hpp"
#include <algorithm>
#include <cmath>
#include <optional>

namespace facial_expression::semantic {

// Stable names: jawOpen, blink.L and blink.R (character left and right), lipOpen.
struct Request { bool jawOpen{}, blinkLeft{}, blinkRight{}, lipOpen{}; };
struct GeometryRequest { geometry::MouthRequest mouth; geometry::EyeRequest eyes; };

enum class Status { NotRequested, Unsupported, Unavailable, Invalid, Valid };
struct Signal {
    Status status{};
    double value{}; // Read only when Valid, including zero.
};
struct Signals { Signal jawOpen, blinkLeft, blinkRight, lipOpen; };

namespace detail {

struct Range { double atZero, atOne; };
struct LidCalibration { Range innerMm, centerMm, outerMm; };

// An enabled eye always needs all three gaps on that side.
struct Calibration {
    std::optional<Range> toothGapMm, jawPitchDeg;
    std::optional<LidCalibration> left, right;
    std::optional<Range> centralLipGapMm;
};
// SSL-EXP-003 C2, f_face000. Both sides share endpoints, never measurements.
inline constexpr LidCalibration c2{{5., .2}, {9., .2}, {6.5, .2}};
// SSL-EXP-002B, f_face000. Pitch moves the saturation gap, never caps opening.
// EML-EXP-003: central lip separation in the standard pose, independent of jaw motion.
inline constexpr Range lips{1.1138950038329227, 32.25453992681818};
inline constexpr Calibration calibrated{Range{3., 38.}, Range{0., 16.5}, c2, c2, lips};

constexpr GeometryRequest RequiredGeometry(Request request, const Calibration& c) {
    return {{request.jawOpen && c.toothGapMm, request.jawOpen && c.jawPitchDeg,
             request.lipOpen && c.centralLipGapMm},
            {request.blinkLeft && c.left, request.blinkRight && c.right}};
}

enum class Direction { Increasing, Decreasing };

inline Signal Normalize(const geometry::Measurement& input, Range range, Direction direction) {
    using State = geometry::Status;
    if (input.status == State::NotRequested || input.status == State::Incomplete)
        return {Status::Unavailable};
    if (input.status != State::Valid || !std::isfinite(input.value) ||
        !std::isfinite(range.atZero) || !std::isfinite(range.atOne))
        return {Status::Invalid};

    const double span = range.atOne - range.atZero;
    const double delta = input.value - range.atZero;
    if (!std::isfinite(span) || !std::isfinite(delta) ||
        (direction == Direction::Increasing ? span <= 0 : span >= 0))
        return {Status::Invalid};
    const double t = delta / span;
    if (!std::isfinite(t)) return {Status::Invalid};
    return {Status::Valid, std::clamp(t, 0., 1.)};
}

inline Signal LinearOnset(double gapMm, Range gap, double pitch) {
    constexpr double onsetMm = 4.3, onsetValue = .10, rotatedEndMm = 23.;
    if (gap.atZero >= onsetMm || gap.atOne < rotatedEndMm) return {Status::Invalid};
    if (gapMm <= gap.atZero) return {Status::Valid, 0.};
    if (gapMm <= onsetMm)
        return {Status::Valid, onsetValue * (gapMm - gap.atZero) / (onsetMm - gap.atZero)};
    const double endMm = std::lerp(gap.atOne, rotatedEndMm, pitch);
    if (gapMm >= endMm) return {Status::Valid, 1.};
    return {Status::Valid, std::lerp(onsetValue, 1., (gapMm - onsetMm) / (endMm - onsetMm))};
}

inline Signal Jaw(const geometry::MouthMeasurements& mouth, geometry::MouthRequest need,
                  const Calibration& c) {
    if (!need.toothGap && !need.jawPitch) return {Status::Unsupported};
    Signal tooth{}, pitch{};
    if (need.toothGap) tooth = Normalize(mouth.toothGapMm, *c.toothGapMm, Direction::Increasing);
    if (need.jawPitch) pitch = Normalize(mouth.jawPitchDeg, *c.jawPitchDeg, Direction::Increasing);
    if (!need.toothGap) return pitch;
    if (!need.jawPitch) return tooth;
    if (tooth.status == Status::Invalid || pitch.status == Status::Invalid) return {Status::Invalid};
    if (tooth.status != Status::Valid || pitch.status != Status::Valid) return {Status::Unavailable};
    return LinearOnset(mouth.toothGapMm.value, *c.toothGapMm, pitch.value);
}

inline Signal Blink(const geometry::EyelidGaps& eye, const LidCalibration& c) {
    const auto inner = Normalize(eye.innerMm, c.innerMm, Direction::Decreasing);
    const auto center = Normalize(eye.centerMm, c.centerMm, Direction::Decreasing);
    const auto outer = Normalize(eye.outerMm, c.outerMm, Direction::Decreasing);
    if (inner.status == Status::Invalid || center.status == Status::Invalid || outer.status == Status::Invalid)
        return {Status::Invalid};
    if (inner.status != Status::Valid || center.status != Status::Valid || outer.status != Status::Valid)
        return {Status::Unavailable};
    return {Status::Valid, (inner.value + center.value + outer.value) / 3.};
}

inline Signals Evaluate(Request request, const geometry::MouthMeasurements& mouth,
                        const geometry::EyeMeasurements& eyes, const Calibration& c) {
    const auto need = RequiredGeometry(request, c);
    Signals out{};
    if (request.jawOpen) out.jawOpen = Jaw(mouth, need.mouth, c);
    if (request.blinkLeft)
        out.blinkLeft = need.eyes.left ? Blink(eyes.left, *c.left) : Signal{Status::Unsupported};
    if (request.blinkRight)
        out.blinkRight = need.eyes.right ? Blink(eyes.right, *c.right) : Signal{Status::Unsupported};
    if (request.lipOpen)
        out.lipOpen = need.mouth.centralLipGap
                    ? Normalize(mouth.centralLipGapMm, *c.centralLipGapMm, Direction::Increasing)
                    : Signal{Status::Unsupported};
    return out;
}

} // namespace detail

constexpr GeometryRequest RequiredGeometry(Request request) {
    return detail::RequiredGeometry(request, detail::calibrated);
}

inline Signals Evaluate(Request request, const geometry::MouthMeasurements& mouth,
                        const geometry::EyeMeasurements& eyes) {
    return detail::Evaluate(request, mouth, eyes, detail::calibrated);
}

} // namespace facial_expression::semantic
