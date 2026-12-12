#pragma once
#include "../semantic/Signals.hpp"
#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace facial_expression::mapping {

struct Target {
    uint32_t part, mesh;
    std::string model, name;
    bool operator==(const Target&) const = default;
};

enum class Rule { BlinkLeft, BlinkRight, JawOpen, LipOpen, MouthOpen };
struct Binding {
    Target target;
    Rule rule;
    double peak = 1.;
};
enum class BindResult { Added, Duplicate, Conflict, Invalid };
struct Result {
    semantic::Status status{};
    double weight{}; // Only Valid carries a weight, including zero.
};

class Profile {
    std::vector<Binding> bindings;

    auto Find(const Target& target) {
        return std::ranges::find(bindings, target, &Binding::target);
    }

public:
    std::span<const Binding> Bindings() const { return bindings; }

    BindResult Bind(Binding binding) {
        const auto& target = binding.target;
        if (target.part >= 5 || target.model.empty() || target.name.empty() ||
            !(binding.peak > 0 && binding.peak <= 1) ||
            binding.rule < Rule::BlinkLeft || binding.rule > Rule::MouthOpen)
            return BindResult::Invalid;
        const auto it = Find(target);
        if (it != bindings.end()) {
            if (it->rule == binding.rule && it->peak == binding.peak) return BindResult::Duplicate;
            return BindResult::Conflict;
        }
        bindings.push_back(std::move(binding));
        return BindResult::Added;
    }

    bool Unbind(const Target& target) {
        const auto it = Find(target);
        if (it == bindings.end()) return false;
        bindings.erase(it);
        return true;
    }

    semantic::Request RequiredSignals() const {
        semantic::Request request{};
        for (const auto& b : bindings) {
            switch (b.rule) {
            case Rule::BlinkLeft: request.blinkLeft = true; break;
            case Rule::BlinkRight: request.blinkRight = true; break;
            case Rule::JawOpen: request.jawOpen = true; break;
            case Rule::LipOpen: request.lipOpen = true; break;
            case Rule::MouthOpen: request.jawOpen = request.lipOpen = true; break;
            }
        }
        return request;
    }
};

namespace detail {
inline semantic::Status Check(const semantic::Signal& signal) {
    using semantic::Status;
    if (signal.status != Status::Valid) return signal.status;
    return signal.value >= 0 && signal.value <= 1 ? Status::Valid : Status::Invalid;
}
} // namespace detail

// The caller supplies signals from one admitted sample and owns target resolution.
inline Result Evaluate(const Binding& binding, const semantic::Signals& signals) {
    using semantic::Status;
    if (!(binding.peak > 0 && binding.peak <= 1)) return {Status::Invalid};
    const auto direct = [&](const semantic::Signal& signal) -> Result {
        const auto status = detail::Check(signal);
        if (status != Status::Valid) return {status};
        return {status, binding.peak * signal.value};
    };
    switch (binding.rule) {
    case Rule::BlinkLeft: return direct(signals.blinkLeft);
    case Rule::BlinkRight: return direct(signals.blinkRight);
    case Rule::JawOpen: return direct(signals.jawOpen);
    case Rule::LipOpen: return direct(signals.lipOpen);
    case Rule::MouthOpen: {
        const auto jaw = detail::Check(signals.jawOpen);
        const auto lip = detail::Check(signals.lipOpen);
        for (auto failure : {Status::Invalid, Status::Unsupported, Status::Unavailable, Status::NotRequested})
            if (jaw == failure || lip == failure) return {failure};
        return {Status::Valid, binding.peak * std::min(signals.jawOpen.value, signals.lipOpen.value)};
    }
    }
    return {Status::Invalid};
}

} // namespace facial_expression::mapping
