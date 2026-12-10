#pragma once
#include "Pose.hpp"
#include "../native/Player.hpp"
#include "../SampleState.hpp"

namespace mouth {
using facial_expression::SampleState;
class Source {
    struct Face {
        facial_expression::native::Selection selection;
        uintptr_t bridge{}, actor{}, model{}, array{}, map{}, rest{}, pattern{}, motion{};
        bool operator==(const Face&) const = default;
    };
    struct Motion {
        std::array<std::array<unsigned char,128>,4> layers{};
        uintptr_t resource{}, data{};
        uint32_t clip{};
        bool operator==(const Motion&) const = default;
    };
    uintptr_t image_;
    Face verified_{};

    bool links(Face& face) const {
        using namespace facial_expression::native;
        if (!Select(Copy, image_, face.selection)) return false;
        const auto player = face.selection.player;
        face.bridge = Ptr(player + 0x126c8);
        face.actor = Ptr(face.bridge + 0x3f0);
        if (!Type(face.bridge, image_, "cpPlCombineArmorCtrl") || !Type(face.actor, image_, "uFacialModel") ||
            Ptr(face.actor + 0x998) != player || Ptr(face.actor + 0x9b0) != player ||
            Value<uint32_t>(face.actor + 0x4a0) != 132) return false;
        face.model = Ptr(face.actor + 0x2a0);
        face.array = Ptr(face.actor + 0x4a8);
        face.map = Ptr(face.actor + 0x4b0);
        face.rest = Ptr(face.model + 0xa8);
        face.pattern = Ptr(face.actor + 0xf48);
        face.motion = Ptr(face.actor + 0x460);
        return face.array && face.map && face.rest && face.motion && Type(face.model, image_, "rModel") &&
            Path(face.model + 12, "pl/f_face/face000/mod/f_face000") && Type(face.pattern, image_, "rFacialPattern");
    }

    bool motion(const Face& face, Motion& out) const {
        using namespace facial_expression::native;
        for (unsigned i = 0; i < out.layers.size(); ++i) {
            const auto layer = face.motion + 0x80 + i * 0x1b0;
            if (!Read(layer, out.layers[i])) return false;
            uint16_t id{};
            std::memcpy(&id, out.layers[i].data() + 10, sizeof(id));
            if (id == 65535) continue;
            if (out.resource || !Read(layer + 0x140, out.resource) || !Read(layer + 0x188, out.clip) ||
                out.clip != (id & 0x1ffu) || !Type(out.resource, image_, "rMotionList")) return false;
            out.data = Ptr(out.resource + 0xa8);
            if (Value<uint32_t>(out.data) != 0x00544d4c) return false;
        }
        return out.resource != 0;
    }

public:
    explicit Source(uintptr_t image) : image_(image) {}

    SampleState capture(Score& score, uintptr_t& player) {
        using namespace facial_expression::native;
        Face before{}, after{};
        if (!links(before)) { verified_ = {}; return SampleState::Unavailable; }
        if (before != verified_) {
            std::array<unsigned char,132*24> rest{};
            if (!Read(before.rest, rest)) return SampleState::Unavailable;
            if (Hash(rest.data(), rest.size()) != restHash ||
                !HexEqual(before.model + 0x1f0, functionMap)) return SampleState::Unsupported;
            verified_ = before;
        }
        std::array<unsigned char,180> context{}, contextAfter{};
        Motion motionBefore{}, motionAfter{};
        std::array<unsigned char,132*192> records{};
        if (!HexEqual(before.map, functionMap)) return SampleState::Unsupported;
        if (!Read(before.actor + 0xfbc, context)) return SampleState::Unavailable;
        if (std::memcmp(context.data(), appearance, 9) || std::memcmp(context.data()+0x8c, appearance+9, 21))
            return SampleState::Unsupported;
        if (!motion(before, motionBefore) || !Read(before.array, records) || !motion(before, motionAfter) ||
            motionBefore != motionAfter || !Read(before.actor + 0xfbc, contextAfter)) return SampleState::Unavailable;
        if (context != contextAfter) return SampleState::InvalidIdentity;
        if (!links(after)) return SampleState::Unavailable;
        if (before != after) return SampleState::InvalidIdentity;
        Pose pose{};
        for (size_t i = 0; i < pose.size(); ++i) {
            const auto& bone = bones[i];
            const auto* record = records.data() + bone.index*192;
            uint32_t function{};
            std::memcpy(&function, record+0xa0, sizeof(function));
            if (function != bone.function || record[0xa4] != bone.parent) return SampleState::Unsupported;
            std::memcpy(pose[i].data(), record+0x70, sizeof(pose[i]));
        }
        player = before.selection.player;
        return measure(pose, score) ? SampleState::Valid : SampleState::Unavailable;
    }
};
}
