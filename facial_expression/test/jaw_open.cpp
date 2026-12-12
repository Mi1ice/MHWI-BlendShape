#define NOMINMAX
#include "../semantic/Signals.hpp"
#include <cmath>
#include <cstdio>
#include <limits>

namespace g = facial_expression::geometry;
namespace s = facial_expression::semantic;
using s::Status;

constexpr g::Measurement valid(double x) { return {g::Status::Valid, 0, x}; }

int main() {
    constexpr s::Request all{true, true, true};
    constexpr auto need = s::RequiredGeometry(all);
    static_assert(need.mouth.toothGap && need.mouth.jawPitch && !need.mouth.centralLipGap);
    static_assert(!need.eyes.left && !need.eyes.right);
    constexpr auto eyes = s::RequiredGeometry({false, true, true});
    static_assert(!eyes.mouth.toothGap && !eyes.mouth.jawPitch && !eyes.mouth.centralLipGap);

    auto jaw = [](g::Measurement gap, g::Measurement pitch) {
        return s::Evaluate({true, false, false}, {gap, pitch, {g::Status::Degenerate}}, {}).jawOpen;
    };
    struct Case { double gap, pitch, expected; };
    for (auto [gap, pitch, expected] : {
            Case{-1., 30., 0.}, {3., 30., 0.}, {3.65, -5., .05}, {4.3, 20., .1},
            {21.15, -1., .55}, {38., 0., 1.}, {17.4, 8.25, .55}, {30.5, 8.25, 1.},
            {13.65, 16.5, .55}, {23., 25., 1.}, {50., -5., 1.}}) {
        const auto result = jaw(valid(gap), valid(pitch));
        if (result.status != Status::Valid || !(std::abs(result.value - expected) <= 1e-12)) {
            std::fprintf(stderr, "jawOpen failed at gap=%g pitch=%g, expected %g, got %g\n",
                         gap, pitch, expected, result.value);
            return 1;
        }
    }

    for (auto bad : {g::Measurement{}, {g::Status::Incomplete}, {g::Status::IdentityMismatch},
                     {g::Status::Degenerate}, valid(std::numeric_limits<double>::quiet_NaN()),
                     valid(std::numeric_limits<double>::infinity())}) {
        const auto expected = bad.status == g::Status::NotRequested || bad.status == g::Status::Incomplete
                            ? Status::Unavailable : Status::Invalid;
        if (jaw(bad, valid(0)).status != expected || jaw(valid(0), bad).status != expected ||
            jaw(valid(42), bad).status != expected) return 2;
    }
    if (jaw({}, {g::Status::Degenerate}).status != Status::Invalid ||
        jaw({g::Status::IdentityMismatch}, {}).status != Status::Invalid) return 3;
    const g::MouthMeasurements m{valid(38), valid(0), valid(-5)};
    const auto result = s::Evaluate(all, m, {});
    if (result.jawOpen.status != Status::Valid || result.jawOpen.value != 1. ||
        result.blinkLeft.status != Status::Unsupported || result.blinkRight.status != Status::Unsupported ||
        s::Evaluate({}, m, {}).jawOpen.status != Status::NotRequested) return 4;
    std::puts("PASS jawOpen calibration, requests and failures");
}
