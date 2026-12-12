#define NOMINMAX
#include "../mapping/Mapping.hpp"
#include <cstdio>
#include <limits>

namespace m = facial_expression::mapping;
namespace s = facial_expression::semantic;
using m::BindResult;
using m::Rule;
using s::Status;

int main() {
    m::Profile p;
    const m::Target left{3, 2, "Kaguya", "blink_L"}, right{3, 2, "Kaguya", "blink_R"};
    const m::Target lash{3, 0, "Kaguya", "blink_L"}, other{0, 5, "Lazuli", "Eye_Close_L"};
    const auto empty = p.RequiredSignals();
    if (empty.blinkLeft || empty.blinkRight || empty.jawOpen || empty.lipOpen || !p.Bindings().empty()) return 1;
    if (p.Bind({left, Rule::BlinkLeft}) != BindResult::Added ||
        p.Bind({left, Rule::BlinkLeft}) != BindResult::Duplicate ||
        p.Bind({left, Rule::BlinkRight}) != BindResult::Conflict ||
        p.Bind({left, Rule::BlinkLeft, .5}) != BindResult::Conflict ||
        p.Bindings().size() != 1 || p.RequiredSignals().blinkRight) return 2;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    for (double bad : {-1., 0., 1.1, nan, inf})
        if (p.Bind({right, Rule::BlinkRight, bad}) != BindResult::Invalid) return 3;
    for (const m::Target& target : {m::Target{5, 0, "x", "y"}, {0, 1, "", "y"}, {0, 2, "x", ""}})
        if (p.Bind({target, Rule::BlinkRight}) != BindResult::Invalid) return 4;
    if (p.Bind({right, static_cast<Rule>(99)}) != BindResult::Invalid ||
        p.Bind({lash, Rule::BlinkLeft, .5}) != BindResult::Added ||
        p.Bind({other, Rule::BlinkLeft}) != BindResult::Added ||
        p.Bind({right, Rule::BlinkRight}) != BindResult::Added ||
        !p.RequiredSignals().blinkLeft || !p.RequiredSignals().blinkRight || p.RequiredSignals().jawOpen)
        return 5;
    s::Signals signals{};
    signals.blinkLeft = {Status::Valid, .8};
    signals.blinkRight = {Status::Valid, 0};
    auto rows = p.Bindings();
    const double expected[]{.8, .4, .8, 0};
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto result = m::Evaluate(rows[i], signals);
        if (result.status != Status::Valid || result.weight != expected[i]) return 6;
    }
    for (auto bad : {Status::NotRequested, Status::Unsupported, Status::Unavailable, Status::Invalid}) {
        signals.blinkLeft = {bad, nan};
        for (const auto& row : rows)
            if (m::Evaluate(row, signals).status != (row.target == right ? Status::Valid : bad)) return 7;
    }
    for (double bad : {-1., 1.01, nan, inf}) {
        signals.blinkLeft = {Status::Valid, bad};
        if (m::Evaluate(rows[0], signals).status != Status::Invalid) return 8;
    }
    if (!p.Unbind(right) || p.Unbind(right) || p.RequiredSignals().blinkRight ||
        p.Bind({right, Rule::JawOpen}) != BindResult::Added || !p.RequiredSignals().jawOpen) return 9;
    m::Profile single;
    if (single.Bind({right, Rule::BlinkRight}) != BindResult::Added ||
        single.Bind({{3, 2, "Other", "blink_R"}, Rule::BlinkRight}) != BindResult::Added ||
        single.Bind({{0, 2, "Kaguya", "blink_R"}, Rule::BlinkRight}) != BindResult::Added ||
        single.Bind({{3, 2, "Kaguya", "Blink_R"}, Rule::BlinkRight}) != BindResult::Added) return 10;
    const auto q = single.RequiredSignals();
    if (!q.blinkRight || q.blinkLeft || q.jawOpen || q.lipOpen || single.Bindings().size() != 4) return 11;
    std::puts("PASS explicit bindings, conflicts, independent eyes and peak weights");
}
