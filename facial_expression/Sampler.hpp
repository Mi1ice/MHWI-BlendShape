#pragma once
#include "Expressions.hpp"
#include "blink/Source.hpp"
#include "mouth/Source.hpp"
#include "native/SupportedImage.hpp"

namespace facial_expression {
class Sampler {
    uintptr_t image_;
    blink::Source blink_;
    mouth::Source mouth_;
    bool checked_{}, supported_{};

public:
    explicit Sampler(uintptr_t image) : image_(image), blink_(image), mouth_(image) {}

    bool needsImageCheck(const Expressions& state) const {
        return (state.enabled || state.mouthEnabled) && !checked_;
    }

    void checkImage() {
        supported_ = native::SupportedImage(image_);
        checked_ = true;
    }

    void capture(Expressions& state) {
        if (state.enabled) {
            std::array<float, 2> pair{};
            uintptr_t sourcePlayer{};
            const auto sample = supported_ ? blink_.Capture(pair, sourcePlayer) : blink::Sample::Unsupported;
            state.sample(sample == blink::Sample::Valid, sample == blink::Sample::Phase, pair, sourcePlayer, GetTickCount64());
        }
        if (state.mouthEnabled)
            state.mouthValid = supported_ && mouth_.capture(state.mouthScore, state.mouthPlayer);
    }
};
}
