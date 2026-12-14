#define NOMINMAX
#include "../execution/Session.hpp"
#include <cassert>
#include <cstdio>

namespace x = facial_expression::execution;
namespace n = facial_expression::native;
namespace m = facial_expression::mapping;
namespace g = facial_expression::geometry;

namespace {
float weight = .25f;
uint64_t handle = 1;
unsigned reads{}, writes{};
bool reject{}, unavailable{};
uint64_t targetId = 1;
const x::EquipmentApi equipment{
    [](MHWI_CharacterSnapshot* snapshot) {
        if (unavailable) return 0;
        snapshot->target_id = targetId;
        snapshot->player_address = 0x100000;
        snapshot->wear[MHWI_HEAD] = handle + 6;
        snapshot->equipment[MHWI_HEAD] = handle == 2 ? MHWI_EquipmentInfo{handle, 1, "other.mod3"}
                                                     : MHWI_EquipmentInfo{handle, 1, "test.mod3"};
        return 1;
    },
    [](uint64_t selection) -> uint64_t { return selection == handle ? handle + 6 : 0; },
    [](uint64_t, uint32_t, uint32_t* count) { *count = 1; return 1; },
    [](uint64_t, uint32_t, uint32_t* status) { *status = MHWI_DATA_LOADED; return 1; },
    [](uint64_t, uint32_t, uint32_t, char* name, uint32_t size) -> uint32_t {
        if (size >= 4) std::memcpy(name, "lid", 4);
        return 4;
    },
    [](uint64_t, uint32_t, uint32_t, float* out) { ++reads; *out = weight; return 1; },
    [](const MHWI_EquipmentWrite* batch, uint32_t count, uint32_t*) -> int {
        assert(count == 1 && batch->handle == handle && !batch->mesh && !batch->key);
        ++writes;
        if (reject) return MHWI_GROUP_REJECTED;
        weight = batch->weight;
        return MHWI_GROUP_ACCEPTED;
    }
};

struct Sample {
    n::FaceFrame frame{};
    n::StandardFacePose standard{};
};

struct Source {
    uint64_t sequence{};
    int64_t now{};
    n::AppearanceContext current{};
    n::Selection selected{};
    bool delayed{};
    void SetTarget(n::Selection target) { if (!delayed) selected = target; }
    n::PoseStatus Latest(uint64_t seen, Sample& sample) const {
        sample.frame.sequence = sequence;
        sample.frame.source.selection = selected;
        return n::CheckFaceFrame(sample.frame, n::PoseStatus::Ready, sample.frame.source, current, seen, now, 100);
    }
};
}

int main() {
    n::FaceFrame frame{};
    frame.sequence = 1;
    auto check = [&](n::AppearanceContext current) {
        return n::CheckFaceFrame(frame, n::PoseStatus::Ready, {}, current, 0, 0, 100);
    };
    for (size_t i = 0; i < frame.appearance.parameters.size(); ++i) {
        auto changed = frame.appearance;
        changed.parameters[i] = 1;
        const bool animation = i == 0xB0 || i == 0xB1;
        assert(check(changed) == (animation ? n::PoseStatus::Ready : n::PoseStatus::AppearanceChanged));
    }
    auto changed = frame.appearance;
    changed.headScale[1] = 1;
    assert(check(changed) == n::PoseStatus::AppearanceChanged);
    changed = frame.appearance;
    changed.headFlags[2] = 1;
    assert(check(changed) == n::PoseStatus::AppearanceChanged);

    Sample sample;
    auto& pose = sample.standard.pose;
    for (const auto& bone : g::bones) {
        pose.functions[bone.function] = bone.index;
        auto& local = pose.bones[bone.index];
        local.function = bone.function;
        local.parent = bone.parentSlot == 255 ? n::noParent : g::bones[bone.parentSlot].index;
        local.rotation[3] = 1;
        local.scale = {1, 1, 1};
        local.valid = n::completeTransform;
        sample.standard.chainComplete[bone.index] = 1;
    }
    Source source;
    x::Session session(equipment);
    const m::Target target{MHWI_HEAD, 0, "test.mod3", "lid"};
    auto tick = [&] { session.Update(source, sample); };
    session.Enable(true);
    assert(session.Bind({target, m::Rule::BlinkLeft}) == m::BindResult::Added);
    tick();
    assert(!writes);
    ++source.sequence;
    reject = true;
    tick();
    reject = false;
    tick();
    assert(!session.HasControl() && reads == 1 && writes == 1 && weight == .25f);
    weight = .4f;
    ++source.sequence;
    tick();
    assert(session.Controls(7, target) && reads == 2 && writes == 2);
    source.now = 100;
    tick();
    assert(writes == 2);
    source.now = 101;
    reject = true;
    tick();
    assert(session.Controls(7, target) && writes == 3);
    assert(session.Unbind(target));
    session.Enable(false);
    reject = false;
    tick();
    assert(!session.HasControl() && weight == .4f && reads == 2 && writes == 4);
    std::puts("PASS failed drive waits for a fresh pose, expired restore retries after unbind and disable");

    source.now = 0;
    session.Enable(true);
    assert(session.Bind({target, m::Rule::BlinkLeft}) == m::BindResult::Added);
    ++source.sequence;
    tick();
    assert(session.Controls(7, target));
    const auto before = writes;
    // Clip 482 changes both bytes during capture and across successive samples.
    sample.frame.appearance.parameters[0xB0] = 0xE2;
    sample.frame.appearance.parameters[0xB1] = 1;
    ++source.sequence;
    tick();
    assert(session.Last().status == n::PoseStatus::Ready && session.Controls(7, target));
    assert(writes == before && sample.frame.appearance.parameters[0xB0] == 0xE2 &&
           sample.frame.appearance.parameters[0xB1] == 1);
    sample.frame.appearance.parameters[0x90] = 1;
    source.current = sample.frame.appearance;
    ++source.sequence;
    tick();
    assert(!session.HasControl() && weight == .4f && writes == before + 1);
    tick();
    assert(!session.HasControl());
    ++source.sequence;
    tick();
    assert(session.Controls(7, target));
    std::puts("PASS animation preserves control, appearance change restores until a fresh pose");

    handle = 2;
    weight = .6f;
    const auto previousWrites = writes;
    ++source.sequence;
    tick();
    assert(!session.HasControl() && writes == previousWrites && weight == .6f);
    handle = 3;
    weight = .7f;
    ++source.sequence;
    tick();
    assert(session.Controls(9, target) && writes == previousWrites + 1);
    session.Enable(false);
    reject = true;
    tick();
    assert(session.Controls(9, target));
    reject = false;
    handle = 4;
    weight = .8f;
    tick();
    assert(!session.HasControl() && writes == previousWrites + 2 && weight == .8f);
    std::puts("PASS same key on another model stays untouched, new wear drops a pending restore");

    session.Enable(true);
    ++source.sequence;
    tick();
    assert(session.HasControl());
    const auto accepted = writes;
    unavailable = true;
    const auto old = source.selected;
    tick();
    assert(session.HasControl() && writes == accepted && !source.selected.player);
    unavailable = false;
    source.selected = old;
    source.delayed = true;
    ++targetId;
    ++handle;
    weight = .75f;
    ++source.sequence;
    tick();
    assert(!session.HasControl() && writes == accepted && weight == .75f);
    source.delayed = false;
    ++source.sequence;
    tick();
    assert(session.HasControl() && writes == accepted + 1);
    session.Enable(false);
    tick();
    assert(!session.HasControl() && weight == .75f && !source.selected.player);
    std::puts("PASS missing snapshot pauses restore, delayed old pose rejected after same-address replacement");
}
