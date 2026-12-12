#define NOMINMAX
#include "../mapping/Mapping.hpp"
#include <cmath>
#include <cstdio>
#include <limits>

namespace g = facial_expression::geometry;
namespace s = facial_expression::semantic;
namespace m = facial_expression::mapping;
using s::Status;

constexpr g::Measurement valid(double x) { return {g::Status::Valid, 0, x}; }

int main() {
    constexpr s::Request lips{false, false, false, true};
    constexpr auto need = s::RequiredGeometry(lips);
    static_assert(need.mouth.centralLipGap && !need.mouth.jawPitch && !need.mouth.toothGap);
    static_assert(!need.eyes.left && !need.eyes.right);
    constexpr double closed = 1.1138950038329227, full = 32.25453992681818;
    for (double x : {-3., closed, (closed + full) / 2, full, 42.}) {
        const auto v = s::Evaluate(lips, {{}, {}, valid(x)}, {});
        if (v.jawOpen.status != Status::NotRequested || v.lipOpen.status != Status::Valid ||
            std::abs(v.lipOpen.value - (x <= closed ? 0. : x >= full ? 1. : .5)) > 1e-12) return 1;
    }
    const auto unsupported = s::detail::Evaluate(lips, {}, {}, {});
    if (unsupported.lipOpen.status != Status::Unsupported) return 2;
    constexpr s::Request both{true, false, false, true};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (auto bad : {g::Measurement{}, {g::Status::Incomplete}, {g::Status::Degenerate},
                     {g::Status::IdentityMismatch}, valid(nan)}) {
        const auto status = bad.status == g::Status::NotRequested || bad.status == g::Status::Incomplete
                          ? Status::Unavailable : Status::Invalid;
        const auto a = s::Evaluate(both, {valid(38), valid(0), bad}, {});
        const auto b = s::Evaluate(both, {bad, valid(0), valid(full)}, {});
        if (a.lipOpen.status != status || a.jawOpen.status != Status::Valid || a.jawOpen.value != 1 ||
            b.jawOpen.status != status || b.lipOpen.status != Status::Valid || b.lipOpen.value != 1) return 3;
    }

    m::Profile p;
    const m::Binding mouth{{3, 2, "Kaguya", "vrc.v_aa"}, m::Rule::MouthOpen, .5};
    if (p.Bind(mouth) != m::BindResult::Added) return 4;
    const auto q = p.RequiredSignals();
    if (!q.jawOpen || !q.lipOpen || q.blinkLeft || q.blinkRight) return 5;
    constexpr Status order[]{Status::Invalid, Status::Unsupported, Status::Unavailable,
                             Status::NotRequested, Status::Valid};
    s::Signals v{};
    for (int i = 0; i < 5; ++i) {
        for (int j = 0; j < 5; ++j) {
            v.jawOpen = {order[i], i == 4 ? 0. : nan};
            v.lipOpen = {order[j], j == 4 ? .6 : nan};
            const auto r = m::Evaluate(mouth, v);
            if (r.status != order[std::min(i, j)] || (r.status == Status::Valid && r.weight != 0)) return 6;
        }
    }
    for (double x : {.3, .8}) {
        v.jawOpen.value = x;
        auto r = m::Evaluate(mouth, v);
        if (r.status != Status::Valid || r.weight != .5 * std::min(x, .6)) return 7;
    }
    v.lipOpen.value = nan;
    if (m::Evaluate(mouth, v).status != Status::Invalid) return 8;
    p.Unbind(mouth.target);
    if (p.Bind({mouth.target, m::Rule::LipOpen}) != m::BindResult::Added ||
        !p.RequiredSignals().lipOpen || p.RequiredSignals().jawOpen) return 9;
    std::puts("PASS lip endpoints, independent faults, mouth minimum and 25 status pairs");
}
