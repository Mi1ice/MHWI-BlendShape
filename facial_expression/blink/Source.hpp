#pragma once
#include "../native/Player.hpp"
#include "../SampleState.hpp"
#include "Pose.hpp"

namespace blink {
using namespace facial_expression::native;
struct Identity {
    Selection selection;
    uintptr_t bridge=0, face=0, aux=0, realModel=0, auxModel=0, realArray=0, auxArray=0,
        realMap=0, auxMap=0, realRest=0, auxRest=0, pattern=0, fmtc=0;
    bool operator==(const Identity&) const = default;
};
using facial_expression::SampleState;
class Source {
    uintptr_t image_;
    bool checkedModels_=false;
    Identity previous_{};
    Appearance appearance_;
    bool Links(Identity& i) const {
        if (!Select(Copy,image_,i.selection)) return false;
        const auto p=i.selection.player;
        i.bridge=Ptr(p+0x126C8); i.face=Ptr(i.bridge+0x3F0);
        if (!Type(i.bridge,image_,"cpPlCombineArmorCtrl") || !Type(i.face,image_,"uFacialModel") ||
            Ptr(i.face+0x998)!=p || Ptr(i.face+0x9B0)!=p) return false;
        i.aux=Ptr(i.face+0xF58);
        if (!Type(i.aux,image_,"uMhDummyActorFacialModel") || Ptr(i.aux+0xB70)!=i.face) return false;
        i.realModel=Ptr(i.face+0x2A0); i.auxModel=Ptr(i.aux+0x2A0);
        if (!Type(i.realModel,image_,"rModel") || !Type(i.auxModel,image_,"rModel") ||
            !Path(i.realModel+12,"pl/f_face/face000/mod/f_face000") ||
            !Path(i.auxModel+12,"pl/m_face/face000/mod/m_face000")) return false;
        if (Value<uint32_t>(i.face+0x4A0)!=132 || Value<uint32_t>(i.aux+0x4A0)!=132) return false;
        i.realArray=Ptr(i.face+0x4A8); i.auxArray=Ptr(i.aux+0x4A8);
        i.realMap=Ptr(i.face+0x4B0); i.auxMap=Ptr(i.aux+0x4B0);
        i.pattern=Ptr(i.face+0xF48); i.fmtc=Ptr(i.face+0xF50);
        i.realRest=Ptr(i.realModel+0xA8); i.auxRest=Ptr(i.auxModel+0xA8);
        return i.realArray && i.auxArray && i.realMap && i.auxMap && i.realRest && i.auxRest;
    }
    bool FingerprintModels(const Identity& i) {
        for (auto model:{i.realModel,i.auxModel}) {
            const auto rest=model==i.realModel?i.realRest:i.auxRest;
            for (const auto& bone:bones) {
                const auto index=model==i.realModel?bone.realIndex:bone.auxIndex;
                if (Value<unsigned char>(model+0x1F0+bone.function)!=index ||
                    Value<float>(rest+index*24+16)!=bone.restY) return false;
            }
        }
        checkedModels_=true; return true;
    }
    static bool Pose(uintptr_t array, uintptr_t map, bool auxiliary, std::array<float,4>& y) {
        for (unsigned n=0;n<4;++n) {
            const auto& bone=bones[n]; const auto index=auxiliary?bone.auxIndex:bone.realIndex;
            const auto at=array+index*192;
            if (Value<unsigned char>(map+bone.function)!=index ||
                Value<int32_t>(at+0xA0)!=bone.function || Value<unsigned char>(at+0xA4)!=bone.parent ||
                !Read(at+0x94,y[n])) return false;
        }
        return true;
    }
public:
    explicit Source(uintptr_t image):image_(image) {}
    SampleState Capture(std::array<float,2>& weights, uintptr_t& player) {
        Identity before{},after{};
        if (!Links(before)) { checkedModels_=false; previous_={}; return SampleState::Unavailable; }
        const bool changed=before!=previous_;
        if (changed) { checkedModels_=false; previous_=before; }
        if (!checkedModels_ && !FingerprintModels(before)) return SampleState::Unsupported;
        std::array<unsigned char,180> context{},contextAfter{};
        if (!Read(before.face+0xFBC,context)) return SampleState::Unavailable;
        Correction correction{},correctionAfter{};
        if (!appearance_.Capture(before.face,before.pattern,before.fmtc,image_,context,correction)) return SampleState::Unsupported;
        std::array<float,4> raw{},real{};
        if (!Pose(before.auxArray,before.auxMap,true,raw) || !Pose(before.realArray,before.realMap,false,real) ||
            !Read(before.face+0xFBC,contextAfter) || !Links(after)) return SampleState::Unavailable;
        if (before!=after) return SampleState::InvalidIdentity;
        player = before.selection.player;
        if (context!=contextAfter ||
            !appearance_.Capture(after.face,after.pattern,after.fmtc,image_,contextAfter,correctionAfter) || correction!=correctionAfter ||
            !ConsistentPose(raw,real,correction)) return changed?SampleState::InvalidIdentity:SampleState::Phase;
        std::array<float,4> canonical{};
        if (!RecoverPose(real,correction,canonical)) return SampleState::Unsupported;
        weights = Closure(canonical);
        return SampleState::Valid;
    }
};
}
