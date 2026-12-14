#pragma once
#include "Player.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace facial_expression::native {

inline constexpr size_t faceBones = 132;
inline constexpr size_t boneStride = 0xC0;
inline constexpr unsigned char noParent = 0xFF;
inline constexpr uint16_t completeTransform = 0x3FF;
using BoneRecords = std::array<unsigned char, faceBones * boneStride>;
using FunctionMap = std::array<unsigned char, 512>;

struct LocalBone {
    std::array<float, 4> rotation;
    std::array<float, 3> scale;
    std::array<float, 3> translation;
    int32_t function;
    uint8_t parent;
    uint8_t flags;
    uint16_t valid; // XYZW rotation, XYZ scale and XYZ translation, in that order.
};
static_assert(sizeof(LocalBone) == 48);

struct FacePose {
    std::array<LocalBone, faceBones> bones{};
    FunctionMap functions{};
};

enum class PoseStatus : uint32_t {
    NoUpdate, Incomplete, Unsupported, SourceLost, IdentityChanged, AppearanceChanged, InvalidPose, Ready, Partial, Stale
};

struct FaceIdentity {
    Selection selection;
    uintptr_t bridge{}, face{}, model{}, rest{}, records{}, map{};
    uintptr_t auxiliary{}, auxiliaryModel{}, auxiliaryRecords{}, auxiliaryMap{};
    uintptr_t controller{}, pattern{}, patternData{}, fmtc{}, reference{};
    bool operator==(const FaceIdentity&) const = default;
};

struct AppearanceContext {
    std::array<unsigned char, 180> parameters{};
    std::array<uint32_t, 3> headScale{};
    std::array<unsigned char, 3> headFlags{};
    bool operator==(const AppearanceContext&) const = default;
};

inline bool SameAppearance(const AppearanceContext& a, const AppearanceContext& b) {
    // The raw parameter block includes the layer 0 animation ID at 0xB0–0xB1.
    return std::equal(a.parameters.begin(), a.parameters.begin() + 0xB0, b.parameters.begin()) &&
           std::equal(a.parameters.begin() + 0xB2, a.parameters.end(), b.parameters.begin() + 0xB2) &&
           a.headScale == b.headScale && a.headFlags == b.headFlags;
}

struct FaceFrame {
    uint64_t sequence{};
    int64_t ticks{};
    FaceIdentity source{};
    AppearanceContext appearance{};
    FacePose pose{};
};

inline PoseStatus DecodeFacePose(const BoneRecords& records, FacePose& pose) {
    bool partial = false;
    for (size_t i = 0; i < faceBones; ++i) {
        const auto* record = records.data() + i * boneStride;
        auto& bone = pose.bones[i];
        std::memcpy(bone.rotation.data(), record + 0x70, sizeof(bone.rotation));
        std::memcpy(bone.scale.data(), record + 0x80, sizeof(bone.scale));
        std::memcpy(bone.translation.data(), record + 0x90, sizeof(bone.translation));
        std::memcpy(&bone.function, record + 0xA0, sizeof(bone.function));
        bone.parent = record[0xA4];
        bone.flags = record[0xA8];
        if (bone.function < 0 || static_cast<size_t>(bone.function) >= pose.functions.size() ||
            pose.functions[static_cast<size_t>(bone.function)] != i ||
            (bone.parent != noParent && bone.parent >= faceBones)) return PoseStatus::InvalidPose;

        bone.valid = 0;
        float squaredNorm = 0;
        for (float lane : bone.rotation) squaredNorm += lane * lane;
        if (std::isfinite(squaredNorm) && std::abs(squaredNorm - 1.f) < 1.e-3f) bone.valid = 0xF;
        for (unsigned axis = 0; axis < 3; ++axis) {
            if (std::isfinite(bone.scale[axis])) bone.valid |= static_cast<uint16_t>(1u << (4 + axis));
            if (std::isfinite(bone.translation[axis])) bone.valid |= static_cast<uint16_t>(1u << (7 + axis));
        }
        if (bone.valid != completeTransform) partial = true;
    }
    for (unsigned index : pose.functions)
        if (index != noParent && index >= faceBones) return PoseStatus::InvalidPose;
    for (size_t i = 0; i < faceBones; ++i) {
        size_t parent = i;
        for (size_t depth = 0; parent != noParent; ++depth) {
            if (depth == faceBones) return PoseStatus::InvalidPose;
            parent = pose.bones[parent].parent;
        }
    }
    return partial ? PoseStatus::Partial : PoseStatus::Ready;
}

inline PoseStatus ReadFaceIdentity(uintptr_t image, Selection selection, FaceIdentity& out) {
    FaceIdentity identity;
    const auto player = selection.player;
    if (!selection.target || !player || Ptr(player) != image + 0x34A6D18 ||
        !(Value<uint8_t>(player + 12) & 0x0E)) return PoseStatus::SourceLost;
    identity.selection = selection;
    identity.bridge = Ptr(player + 0x126C8);
    identity.face = Ptr(identity.bridge + 0x3F0);
    const auto face = identity.face;
    if (!Type(identity.bridge, image, "cpPlCombineArmorCtrl") ||
        Ptr(face) != image + 0x3451520 ||
        Ptr(face + 0x998) != player || Ptr(face + 0x9B0) != player) return PoseStatus::SourceLost;

    identity.model = Ptr(face + 0x2A0);
    identity.auxiliary = Ptr(face + 0xF58);
    const auto auxiliary = identity.auxiliary;
    if (!auxiliary || Ptr(auxiliary + 0xB70) != face) return PoseStatus::SourceLost;
    identity.auxiliaryModel = Ptr(auxiliary + 0x2A0);
    if (Ptr(auxiliary) != image + 0x34980A8 ||
        !Type(identity.model, image, "rModel") || !Type(identity.auxiliaryModel, image, "rModel") ||
        !Path(identity.model + 12, "pl/f_face/face000/mod/f_face000") ||
        !Path(identity.auxiliaryModel + 12, "pl/m_face/face000/mod/m_face000") ||
        Value<uint32_t>(face + 0x4A0) != faceBones ||
        Value<uint32_t>(auxiliary + 0x4A0) != faceBones) return PoseStatus::Unsupported;

    identity.records = Ptr(face + 0x4A8);
    identity.map = Ptr(face + 0x4B0);
    identity.rest = Ptr(identity.model + 0xA8);
    identity.auxiliaryRecords = Ptr(auxiliary + 0x4A8);
    identity.auxiliaryMap = Ptr(auxiliary + 0x4B0);
    identity.controller = Ptr(face + 0x460);
    identity.pattern = Ptr(face + 0xF48);
    identity.patternData = Ptr(identity.pattern + 0xA8);
    identity.fmtc = Ptr(face + 0xF50);
    identity.reference = Ptr(face + 0xF70);
    if (!identity.records || !identity.map || !identity.rest || !identity.auxiliaryRecords ||
        !identity.auxiliaryMap || !identity.patternData || !identity.reference) return PoseStatus::SourceLost;
    if (!identity.controller || Ptr(identity.controller + 0x60) != face || Ptr(face + 0x468) ||
        !Type(identity.pattern, image, "rFacialPattern") ||
        !Type(identity.fmtc, image, "rFacialMotionTransControll") ||
        !Path(identity.pattern + 12, "common/face_edit/face_edit_female") ||
        !Path(identity.fmtc + 12, "common/face_edit/face_edit_mot_trans_ctrl")) return PoseStatus::Unsupported;
    out = identity;
    return PoseStatus::Ready;
}

inline bool ReadAppearance(const FaceIdentity& source, AppearanceContext& appearance) {
    return Read(source.face + 0xFBC, appearance.parameters) &&
        Read(source.face + 0x9E0, appearance.headScale) &&
        Read(source.face + 0xEC8, appearance.headFlags);
}

inline PoseStatus CheckFaceFrame(const FaceFrame& frame, PoseStatus result,
                                 const FaceIdentity& current, const AppearanceContext& appearance,
                                 uint64_t lastSequence, int64_t now, int64_t maxAge) {
    if (result != PoseStatus::Ready && result != PoseStatus::Partial) return result;
    if (frame.source != current) return PoseStatus::IdentityChanged;
    if (!SameAppearance(frame.appearance, appearance)) return PoseStatus::AppearanceChanged;
    if (now < frame.ticks || now - frame.ticks > maxAge) return PoseStatus::Stale;
    return frame.sequence > lastSequence ? result : PoseStatus::NoUpdate;
}

}
