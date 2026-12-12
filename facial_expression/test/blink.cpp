#define NOMINMAX
#include "../semantic/Signals.hpp"
#include <cmath>
#include <cstdio>
#include <limits>

namespace g = facial_expression::geometry;
namespace s = facial_expression::semantic;
using s::Status;

constexpr g::Measurement valid(double v) { return {g::Status::Valid, 0, v}; }
constexpr s::Request all{true, true, true};
constexpr g::MouthMeasurements mouth{valid(38), valid(0), {g::Status::Degenerate}};
constexpr g::EyelidGaps open{valid(5), valid(9), valid(6.5), {g::Status::Incomplete}};
constexpr g::EyelidGaps closed{valid(.2), valid(.2), valid(.2), valid(100)};

bool matches(s::Signal v, bool requested, double expected) {
    return requested ? v.status == Status::Valid && std::abs(v.value - expected) <= 1e-12
                     : v.status == Status::NotRequested;
}

int main() {
    constexpr auto left = s::RequiredGeometry({false, true, false});
    static_assert(left.eyes.left && !left.eyes.right && !left.mouth.toothGap && !left.mouth.jawPitch);
    for (int mask = 0; mask < 8; ++mask) {
        const s::Request q{bool(mask & 1), bool(mask & 2), bool(mask & 4)};
        const auto need = s::RequiredGeometry(q);
        if (need.mouth.toothGap != q.jawOpen || need.mouth.jawPitch != q.jawOpen ||
            need.mouth.centralLipGap || need.eyes.left != q.blinkLeft || need.eyes.right != q.blinkRight)
            return 1;
        const auto out = s::Evaluate(q, mouth, {open, closed});
        if (!matches(out.jawOpen, q.jawOpen, 1) || !matches(out.blinkLeft, q.blinkLeft, 0) ||
            !matches(out.blinkRight, q.blinkRight, 1)) return 2;
    }

    // Each point saturates before averaging. The diagnostic mean is unused.
    const g::EyelidGaps partial{valid(-2), valid(12), valid(3.35), {}};
    const auto mixed = s::Evaluate(all, {}, {partial, {valid(2.6), valid(9), valid(6.5), {}}});
    if (mixed.jawOpen.status != Status::Unavailable || !matches(mixed.blinkLeft, true, .5) ||
        !matches(mixed.blinkRight, true, 1. / 6)) return 3;

    for (bool badLeft : {true, false}) {
        for (auto point : {&g::EyelidGaps::innerMm, &g::EyelidGaps::centerMm, &g::EyelidGaps::outerMm}) {
            for (auto bad : {g::Measurement{}, {g::Status::Incomplete}, {g::Status::IdentityMismatch},
                             {g::Status::Degenerate}, valid(std::numeric_limits<double>::quiet_NaN()),
                             valid(std::numeric_limits<double>::infinity())}) {
                g::EyeMeasurements eyes{closed, closed};
                (badLeft ? eyes.left : eyes.right).*point = bad;
                const auto out = s::Evaluate(all, mouth, eyes);
                const auto status = bad.status == g::Status::NotRequested || bad.status == g::Status::Incomplete
                                  ? Status::Unavailable : Status::Invalid;
                if ((badLeft ? out.blinkLeft : out.blinkRight).status != status ||
                    !matches(badLeft ? out.blinkRight : out.blinkLeft, true, 1) ||
                    !matches(out.jawOpen, true, 1)) return 4;
            }
        }
    }
    auto conflict = open;
    conflict.innerMm = {g::Status::Incomplete};
    conflict.outerMm = {g::Status::Degenerate};
    if (s::Evaluate(all, mouth, {conflict, open}).blinkLeft.status != Status::Invalid) return 5;
    if (!matches(s::Evaluate(all, mouth, {open, closed}).blinkLeft, true, 0)) return 6;
    std::puts("PASS C2 endpoints, requests, per-point clipping, isolation and recovery");
}
