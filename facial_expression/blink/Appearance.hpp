#pragma once
#include "../native/Memory.hpp"
#include "AppearanceCalibration.hpp"
#include <algorithm>
#include <cmath>

namespace blink {
using namespace facial_expression::native;
struct Correction {
    std::array<float,4> reference{},scale{},offset{};
    bool operator==(const Correction&) const = default;
};
class Appearance {
    uintptr_t pattern_=0,data_=0,references_=0;
    std::array<std::vector<float>,4> values_;
public:
    bool Capture(uintptr_t face,uintptr_t pattern,uintptr_t fmtc,uintptr_t image,
                 const std::array<unsigned char,180>& state,Correction& out) {
        int32_t mode=0; uint32_t gender=0;
        std::memcpy(&mode,state.data(),4); std::memcpy(&gender,state.data()+0x98,4);
        constexpr unsigned char flags[]{1,0,0,0,0};
        if (mode!=-1 || gender!=1 || std::memcmp(state.data()+4,flags,5)) return false;
        std::array<int,5> parameters{};
        for (unsigned i=0;i<5;++i) parameters[i]=static_cast<signed char>(state[0x9C+i]);
        // Native regional lookup uses the signed eye selector without clamping.
        if (parameters[2]<0 || parameters[2]>100) return false;
        const auto data=Ptr(pattern+0xA8),references=Ptr(face+0xF70);
        if (!data || !references) return false;
        if (pattern!=pattern_ || data!=data_ || references!=references_) {
            pattern_=data_=references_=0;
            if (!Type(pattern,image,"rFacialPattern") || !Path(pattern+12,"common/face_edit/face_edit_female") ||
                !HexEqual(data,fcpHeader)) return false;
            for (unsigned i=0;i<4;++i) {
                const auto& curve=curves[i]; const auto at=data+24+curve.index*32;
                const auto payload=Ptr(at);
                if (!HexEqual(at+8,curve.metadata) || (payload!=curve.offset && payload!=data+curve.offset)) return false;
                values_[i].resize(curve.size/4);
                if (!Copy(data+curve.offset,values_[i].data(),curve.size) || Hash(values_[i].data(),curve.size)!=curve.sha) return false;
            }
            pattern_=pattern;data_=data;references_=references;
        }
        if (!Type(fmtc,image,"rFacialMotionTransControll") || !Path(fmtc+12,"common/face_edit/face_edit_mot_trans_ctrl")) return false;
        float upper=0,lower=0;
        if (!Read(fmtc+16*(gender*100+parameters[2]+211)+4,upper) ||
            !Read(fmtc+16*(gender*100+parameters[2]+411)+4,lower) || !std::isfinite(upper) || !std::isfinite(lower)) return false;
        Correction candidate{};
        for (unsigned i=0;i<4;++i) {
            const auto& values=values_[i]; float reference=0;
            if (!Read(references+curves[i].index*16+4,reference) || reference!=values[1]) return false;
            float offset=0;
            for (unsigned j=0;j<5;++j) {
                const unsigned index=static_cast<unsigned>(std::clamp(parameters[j],0,100))+j*100+1;
                // Native FCP skips an out-of-range sample; selector 100 in the last group gives 501.
                if (index>=values.size()/3) continue;
                offset+=values[index*3+1]-reference;
            }
            if (!std::isfinite(offset)) return false;
            candidate.reference[i]=reference;candidate.offset[i]=offset;candidate.scale[i]=(i%2)?lower:upper;
        }
        if (Ptr(pattern+0xA8)!=data || Ptr(face+0xF70)!=references) return false;
        out=candidate;return true;
    }
};
}
