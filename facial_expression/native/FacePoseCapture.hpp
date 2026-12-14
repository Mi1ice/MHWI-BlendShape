#pragma once
#include "FacePose.hpp"
#include "FaceAppearance.hpp"
#include "SupportedImage.hpp"
#include <atomic>
#include <safetyhook.hpp>
#include <utility>

namespace facial_expression::native {

enum PoseStage : uint32_t {
    Began = 1, Copied = 2, Corrected = 4, BeforeBlend = 8, AfterBlend = 16,
    MatrixInput = 32, MatrixReturn = 64, Finished = 128
};

struct MotionFrameEvidence {
    uintptr_t resource{}, data{};
    uint32_t boundClip{UINT32_MAX}, stockHeader{};
    float frame{}, auxiliarySourceFrame{};
};
static_assert(sizeof(MotionFrameEvidence) == 32);

struct StageEvidence {
    uint32_t stages{}, thread{}, matrixBones{}, directCorrection{};
    uint64_t matrixFlags{};
    std::array<float, 16> modelMatrix{};
    std::array<uint16_t, 4> animation{}, layerFlags{};
    std::array<float, 4> coefficient{};
    std::array<uint32_t, 4> blendLayer{};
    std::array<uint8_t, 4> blendFlags{};
    std::array<float, 4> auxiliaryY{}, copiedY{}, correctedY{}, oldY{}, mixedY{}, matrixY{};
    std::array<uint8_t, faceBones> matrixOrder{};
    std::array<std::array<float, 16>, faceBones> cpuMatrices{};
    AppearanceContext beforeCorrection{};
    std::array<MotionFrameEvidence, 4> motionFrames{};
};

struct PoseUpdate {
    FaceFrame frame;
    StageEvidence evidence;
    PoseStatus status{};
    AppearanceTrace appearance;
    StandardFacePose standard;
};

inline bool HasFacePose(PoseStatus status) {
    return status == PoseStatus::Ready || status == PoseStatus::Partial;
}

class FacePoseCapture {
    static inline FacePoseCapture* active_{};
    struct Pending {
        PoseUpdate update;
        uintptr_t actor{};
        bool copied{};
    };
    static Pending& Current() {
        static thread_local Pending pending{};
        return pending;
    }
    struct CacheSave {
        uintptr_t controller{}, address{};
        uint64_t previous{};
        MotionCache before{};
    };
    static CacheSave& CacheWrite() {
        static thread_local CacheSave save;
        return save;
    }
    struct Site {
        uintptr_t rva;
        const char* bytes;
        size_t displaced;
        safetyhook::MidHookFn callback;
    };

    uintptr_t image_{};
    std::array<SafetyHookMid, 13> hooks_;
    std::atomic_bool installed_{false};
    std::atomic_uint64_t nextSequence_{0};
    SRWLOCK lock_ = SRWLOCK_INIT;
    Selection target_{};
    Selection Target() {
        AcquireSRWLockShared(&lock_);
        const auto target = target_;
        ReleaseSRWLockShared(&lock_);
        return target;
    }
    PoseUpdate latest_{};
    FaceAppearance normalization_{};
    int64_t maxAge_{};

    static int64_t Clock() {
        LARGE_INTEGER value{};
        QueryPerformanceCounter(&value);
        return value.QuadPart;
    }
    static Pending* Match(uintptr_t actor) {
        if (!active_->installed_.load(std::memory_order_acquire)) return nullptr;
        auto& pending = Current();
        return actor && pending.actor == actor ? &pending : nullptr;
    }
    static bool SameUpdate(Pending& pending, bool establishAppearance = false) {
        FaceIdentity identity;
        auto& update = pending.update;
        auto status = ReadFaceIdentity(active_->image_, active_->Target(), identity);
        if (status == PoseStatus::Ready && update.frame.source != identity) status = PoseStatus::IdentityChanged;
        if (status == PoseStatus::Ready) {
            AppearanceContext appearance;
            if (!ReadAppearance(identity, appearance)) status = PoseStatus::SourceLost;
            else if (establishAppearance) update.frame.appearance = appearance;
            else if (!SameAppearance(update.frame.appearance, appearance)) status = PoseStatus::AppearanceChanged;
        }
        if (status == PoseStatus::Ready) return true;
        update.status = status;
        return false;
    }
    static void ReadY(uintptr_t records, uintptr_t map, std::array<float, 4>& values) {
        constexpr unsigned functions[]{321, 325, 334, 338};
        for (size_t i = 0; i < values.size(); ++i) {
            uint8_t index = noParent;
            values[i] = std::numeric_limits<float>::quiet_NaN();
            if (Read(map + functions[i], index) && index < faceBones)
                Read(records + index * boneStride + 0x94, values[i]);
        }
    }
    static bool ReadTrs(uintptr_t array, std::array<PoseTrs, faceBones>& out,
                        std::array<uint8_t, faceBones>* flags = nullptr) {
        BoneRecords records;
        if (!Read(array, records)) return false;
        for (size_t i = 0; i < out.size(); ++i) {
            const auto* record = records.data() + i * boneStride;
            auto& bone = out[i];
            std::memcpy(bone.rotation.data(), record + 0x70, sizeof(bone.rotation));
            std::memcpy(bone.scale.data(), record + 0x80, sizeof(bone.scale));
            std::memcpy(bone.translation.data(), record + 0x90, sizeof(bone.translation));
            if (flags) (*flags)[i] = record[0xA8];
        }
        return true;
    }
    static void BeforeSave(SafetyHookContext& cpu) {
        auto& capture = *active_;
        if (!capture.installed_.load(std::memory_order_acquire) ||
            Ptr(cpu.rsp) != capture.image_ + 0x237AEF4) return;
        auto& save = CacheWrite();
        save.controller = 0;
        FaceIdentity source;
        if (ReadFaceIdentity(capture.image_, capture.Target(), source) != PoseStatus::Ready || source.controller != cpu.rcx) return;
        AcquireSRWLockShared(&capture.lock_);
        if (capture.target_ == source.selection && capture.latest_.frame.source == source &&
            HasFacePose(capture.latest_.status))
            save.previous = capture.latest_.frame.sequence;
        else save.previous = 0;
        ReleaseSRWLockShared(&capture.lock_);
        save.address = Ptr(cpu.rcx + 0x7C0);
        if (save.previous && Read(save.address, save.before)) save.controller = cpu.rcx;
    }
    static void AfterSave(SafetyHookContext& cpu) {
        auto& save = CacheWrite();
        if (!save.controller || save.controller != cpu.rbx) return;
        save.controller = 0;
        MotionCache after;
        if (Ptr(cpu.rbx + 0x7C0) != save.address || !Read(save.address, after)) return;
        auto& capture = *active_;
        AcquireSRWLockExclusive(&capture.lock_);
        if (capture.latest_.frame.source.selection == capture.target_ &&
            capture.latest_.frame.sequence == save.previous &&
            capture.latest_.frame.source.controller == cpu.rbx)
            capture.normalization_.SavedCache(capture.latest_.frame, capture.latest_.standard, save.before, after);
        ReleaseSRWLockExclusive(&capture.lock_);
    }
    static void Begin(SafetyHookContext& cpu) {
        if (!active_->installed_.load(std::memory_order_acquire)) return;
        FaceIdentity source;
        const auto status = ReadFaceIdentity(active_->image_, active_->Target(), source);
        if (status != PoseStatus::Ready || source.face != cpu.rbx) return;
        auto& pending = Current();
        pending = {};
        pending.actor = cpu.rbx;
        auto& update = pending.update;
        update.frame.sequence = active_->nextSequence_.fetch_add(1, std::memory_order_relaxed) + 1;
        update.frame.ticks = Clock();
        update.frame.source = source;
        update.evidence.thread = GetCurrentThreadId();
        update.evidence.stages = Began;
        update.status = PoseStatus::Incomplete;
        uint8_t directCorrection{};
        if (!Read(source.face + 0x561, directCorrection) ||
            !ReadAppearance(source, update.evidence.beforeCorrection)) update.status = PoseStatus::SourceLost;
        update.evidence.directCorrection = directCorrection != 0;
        ReadY(source.auxiliaryRecords, source.auxiliaryMap, update.evidence.auxiliaryY);
    }
    static void EnterCopy(SafetyHookContext& cpu) {
        auto* pending = Match(Ptr(cpu.rcx + 0xB70));
        if (pending && cpu.rcx == pending->update.frame.source.auxiliary &&
            Ptr(cpu.rsp) == active_->image_ + 0x1CDEF46) pending->copied = true;
    }
    static void ReturnCopy(SafetyHookContext& cpu) {
        auto* pending = Match(cpu.rdi);
        if (!pending || !pending->copied) return;
        auto& update = pending->update;
        ReadY(update.frame.source.records, update.frame.source.map, update.evidence.copiedY);
        update.appearance.hasReference = ReadTrs(update.frame.source.records, update.appearance.reference);
        update.evidence.stages |= Copied;
    }
    static void ReturnCorrection(SafetyHookContext& cpu) {
        if (cpu.rbx != cpu.rdi + 0xF40) return;
        if (auto* pending = Match(cpu.rdi)) pending->update.evidence.stages |= Corrected;
    }
    static void BeforeMix(SafetyHookContext& cpu) {
        auto* pending = Match(cpu.rbx);
        if (!pending || pending->update.status != PoseStatus::Incomplete || !SameUpdate(*pending, true)) return;
        auto& update = pending->update;
        const auto& source = update.frame.source;
        auto& evidence = update.evidence;
        const auto controller = source.controller;
        update.appearance.hasCorrection = (evidence.stages & Corrected) &&
            ReadTrs(source.records, update.appearance.corrected);
        for (unsigned i = 0; i < 4; ++i) {
            const auto layer = controller + 0x80 + i * 0x1B0;
            Read(layer + 0x0A, evidence.animation[i]);
            Read(layer + 0x0C, evidence.layerFlags[i]);
            Read(layer + 0x70, evidence.coefficient[i]);
            if (evidence.animation[i] == 0xffff) continue;
            auto& motion = evidence.motionFrames[i];
            if (!Read(layer + 0x60, motion.frame) || !Read(layer + 0x5C, motion.auxiliarySourceFrame) ||
                !Read(layer + 0x188, motion.boundClip) || !Read(layer + 0x140, motion.resource)) continue;
            if (!Type(motion.resource, active_->image_, "rMotionList") ||
                !Path(motion.resource + 12, "pl/common/face_mot/pl_face")) continue;
            motion.data = Ptr(motion.resource + 0xA8);
            if (Value<uint32_t>(motion.data) == 0x00544D4C) Read(motion.data + 4, motion.stockHeader);
        }
        const auto cache = Ptr(controller + 0x7C0);
        constexpr unsigned functions[]{321, 325, 334, 338};
        for (size_t i = 0; i < evidence.oldY.size(); ++i) {
            uint8_t index = noParent;
            evidence.blendLayer[i] = UINT32_MAX;
            evidence.oldY[i] = std::numeric_limits<float>::quiet_NaN();
            if (!Read(source.map + functions[i], index) || index >= faceBones) continue;
            Read(source.records + index * boneStride + 0xA8, evidence.blendFlags[i]);
            if (!cache) continue;
            Read(cache + index * 0x40, evidence.blendLayer[i]);
            Read(cache + index * 0x40 + 0x24, evidence.oldY[i]);
        }
        ReadY(source.records, source.map, evidence.correctedY);
        evidence.stages |= BeforeBlend;
    }
    static void EnterBlend(SafetyHookContext& cpu) {
        const auto face = Ptr(cpu.rcx + 0x60);
        auto* pending = Match(face);
        if (!pending || !(pending->update.evidence.stages & BeforeBlend) ||
            pending->update.frame.source.controller != cpu.rcx) return;
        auto& trace = pending->update.appearance;
        trace.hasBlend = ReadTrs(pending->update.frame.source.records, trace.nativeTarget, &trace.flags);
        for (unsigned i = 0; i < 4; ++i) {
            const auto layer = cpu.rcx + 0x80 + i * 0x1B0;
            uint16_t flags{};
            if (!Read(layer + 0x0C, flags) || !Read(layer + 0x70, trace.weights[i])) trace.hasBlend = false;
            trace.activeBlend = trace.activeBlend || (flags & 0x100) != 0;
        }
        if (trace.activeBlend) trace.hasCache = Read(Ptr(cpu.rcx + 0x7C0), trace.cache);
    }
    static void LateHead(SafetyHookContext& cpu) {
        auto* pending = Match(cpu.rbx);
        if (!pending || !(pending->update.evidence.stages & AfterBlend)) return;
        const auto& source = pending->update.frame.source;
        uint8_t index = noParent;
        if (Read(source.map + 4, index) && index < faceBones &&
            cpu.rcx == source.records + index * boneStride && cpu.rcx == cpu.rdi)
            pending->update.appearance.lateHead = true;
    }
    static void AfterMix(SafetyHookContext& cpu) {
        auto* pending = Match(cpu.rbx);
        if (!pending || !(pending->update.evidence.stages & BeforeBlend)) return;
        auto& update = pending->update;
        ReadY(update.frame.source.records, update.frame.source.map, update.evidence.mixedY);
        update.evidence.stages |= AfterBlend;
    }
    static void EnterMatrix(SafetyHookContext& cpu) {
        if (Ptr(cpu.rsp) != active_->image_ + 0x223BDB7) return;
        auto* pending = Match(cpu.rcx);
        if (!pending || !(pending->update.evidence.stages & AfterBlend) || !SameUpdate(*pending)) return;
        auto& update = pending->update;
        auto& frame = update.frame;
        auto& evidence = update.evidence;
        BoneRecords records;
        FunctionMap modelMap;
        if (cpu.r8 != faceBones || cpu.rdx != Ptr(cpu.rcx + 0x4B8) || !cpu.rdx ||
            !Read(cpu.rcx + 0x4D0, evidence.matrixFlags) || (evidence.matrixFlags & (1ull << 60))) return;
        if (!Read(cpu.rcx + 0x1D0, evidence.modelMatrix) || !Read(frame.source.records, records) ||
            !Read(frame.source.map, frame.pose.functions) || !Read(frame.source.model + 0x1F0, modelMap)) {
            update.status = PoseStatus::SourceLost;
            return;
        }
        if (modelMap != frame.pose.functions) {
            update.status = PoseStatus::InvalidPose;
            return;
        }
        update.status = DecodeFacePose(records, frame.pose);
        ReadY(frame.source.records, frame.source.map, evidence.matrixY);
        evidence.stages |= MatrixInput;
    }
    static void ReturnMatrix(SafetyHookContext& cpu) {
        auto* pending = Match(cpu.rbx);
        if (!pending || !(pending->update.evidence.stages & MatrixInput) || !SameUpdate(*pending)) return;
        auto& update = pending->update;
        const auto& frame = update.frame;
        BoneRecords records;
        auto& evidence = update.evidence;
        if (!Read(frame.source.records, records) || !Read(Ptr(cpu.rbx + 0x4B8), evidence.matrixOrder)) {
            update.status = PoseStatus::SourceLost;
            return;
        }
        std::array<bool, faceBones> seen{};
        for (unsigned i : evidence.matrixOrder) {
            if (i >= faceBones || seen[i]) {
                update.status = PoseStatus::InvalidPose;
                return;
            }
            seen[i] = true;
            const auto& bone = frame.pose.bones[i];
            const auto* record = records.data() + i * boneStride;
            if (std::memcmp(bone.rotation.data(), record + 0x70, sizeof(bone.rotation)) ||
                std::memcmp(bone.scale.data(), record + 0x80, sizeof(bone.scale)) ||
                std::memcmp(bone.translation.data(), record + 0x90, sizeof(bone.translation))) {
                update.status = PoseStatus::InvalidPose;
                return;
            }
            auto& matrix = evidence.cpuMatrices[i];
            std::memcpy(matrix.data(), record + 0x20, sizeof(matrix));
            if (bone.flags & 0x20) continue;
            bool finite = true;
            for (float lane : matrix) finite = finite && std::isfinite(lane);
            if (finite) ++evidence.matrixBones;
            else if (update.status == PoseStatus::Ready) update.status = PoseStatus::Partial;
        }
        update.evidence.stages |= MatrixReturn;
    }
    static void Finish(SafetyHookContext& cpu) {
        auto* pending = Match(cpu.rbx);
        if (!pending) return;
        auto& update = pending->update;
        update.evidence.stages |= Finished;
        if (HasFacePose(update.status)) {
            if (!(update.evidence.stages & MatrixReturn)) update.status = PoseStatus::Incomplete;
            else if (SameUpdate(*pending)) update.frame.ticks = Clock();
        }
        auto& capture = *active_;
        AcquireSRWLockExclusive(&capture.lock_);
        if (update.frame.source.selection == capture.target_ &&
            update.frame.sequence > capture.latest_.frame.sequence) {
            if (HasFacePose(update.status))
                update.standard = capture.normalization_.Evaluate(update.frame, update.appearance);
            capture.latest_ = update;
        }
        ReleaseSRWLockExclusive(&capture.lock_);
        pending->actor = 0;
    }
public:
    FacePoseCapture() = default;
    FacePoseCapture(const FacePoseCapture&) = delete;
    FacePoseCapture& operator=(const FacePoseCapture&) = delete;

    // The owner pins its module and keeps this observer alive until game exit.
    bool Install(uintptr_t image, bool* createFailed = nullptr) {
        if (createFailed) *createFailed = false;
        if (active_ || !SupportedImage(image)) return false;
        LARGE_INTEGER frequency{};
        if (!QueryPerformanceFrequency(&frequency)) return false;
        const Site sites[]{
            {0x1FBCF90, "80bb6105000000750e", 7, Begin},
            {0x1FAE400, "40574883ec40488b81700b0000", 6, EnterCopy},
            {0x1CDEF46, "33d2488bcfe860725500", 5, ReturnCopy},
            {0x1CDEFE9, "89b32c01000080bb8300000000", 6, ReturnCorrection},
            {0x1FBCFB3, "488b03488bcbc683a506000001", 6, BeforeMix},
            {0x1FBCFC6, "488b03488bcbff9018010000", 6, AfterMix},
            {0x223B870, "48897424185741544155415641574883ec20", 5, EnterMatrix},
            {0x223BDB7, "4883bba002000000", 8, ReturnMatrix},
            {0x1FBCFD2, "c683a506000000488b8bb0060000", 7, Finish},
            {0x237B7B0, "4053555657", 5, BeforeSave},
            {0x237AEF4, "0f1f40000f1f840000000000", 12, AfterSave},
            {0x237B170, "40554883ec70", 6, EnterBlend},
            {0x204DBA0, "e86bd5c8fe", 5, LateHead},
        };
        static_assert(std::size(sites) == std::tuple_size_v<decltype(hooks_)>);
        // Keep disabled hooks local so every preparation failure releases the whole batch.
        decltype(hooks_) prepared{};
        for (size_t i = 0; i < prepared.size(); ++i) {
            const auto& site = sites[i];
            if (!HexEqual(image + site.rva, site.bytes)) return false;
            prepared[i] = safetyhook::create_mid(image + site.rva, site.callback, SafetyHookMid::StartDisabled);
            if (!prepared[i]) {
                if (createFailed) *createFailed = true;
                return false;
            }
            if (prepared[i].original_bytes().size() != site.displaced) return false;
        }
        hooks_ = std::move(prepared);
        maxAge_ = frequency.QuadPart / 10;
        image_ = image;
        active_ = this;
        for (auto& hook : hooks_) {
            if (hook.enable()) continue;
            for (auto& installed : hooks_) installed.reset();
            return false;
        }
        installed_.store(true, std::memory_order_release);
        return true;
    }

    // The single update worker supplies a value copy. Never call the host from a hook.
    void SetTarget(Selection target) {
        AcquireSRWLockExclusive(&lock_);
        if (target_ != target) {
            target_ = target;
            // Exclude in-flight updates even on disable/re-enable of the same target.
            latest_.frame.sequence = nextSequence_.load(std::memory_order_relaxed);
            latest_.status = PoseStatus::NoUpdate;
        }
        ReleaseSRWLockExclusive(&lock_);
    }

    PoseStatus Latest(uint64_t lastSequence, PoseUpdate& out) {
        if (!installed_.load(std::memory_order_acquire)) return PoseStatus::Unsupported;
        AcquireSRWLockShared(&lock_);
        out = latest_;
        const auto target = target_;
        ReleaseSRWLockShared(&lock_);
        FaceIdentity current;
        const auto source = ReadFaceIdentity(image_, target, current);
        if (source != PoseStatus::Ready) return source;
        AppearanceContext appearance;
        if (!ReadAppearance(current, appearance)) return PoseStatus::SourceLost;
        return CheckFaceFrame(out.frame, out.status, current, appearance, lastSequence, Clock(), maxAge_);
    }
};

}
