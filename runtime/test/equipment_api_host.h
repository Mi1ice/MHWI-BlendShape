#pragma once
#include "player_fixture.h"
#include <atomic>
#include <cassert>
#include <iostream>
#include <memory>
#include <mutex>

#define MHWI_BLEND_SHAPE_EXPORTS
#include <string_view>
#include "../include/equipment_api.h"
#include "../src/equipment_preview.h"
#include "../src/mesh_upload.h"
#include "../src/observer_log.h"

namespace {
std::atomic<bool> equipment_reader_ready{true}, runtime_ready{true};
#include "../src/equipped_meshes.inc"
std::mutex state_mutex;
struct Pair { unsigned part; };
using PairKey = unsigned;
using WeightPair = Pair;
#include "../src/equipment_pending.inc"
}
#include "../src/equipment_files.inc"
#include "load_fixture_file.h"
#include "../src/equipment_coordination.inc"
#include "../src/equipment_api.inc"

namespace {
uint64_t fixture_frame{};
const auto& active_weights = equipment_weights.wears();
const auto& requested_groups = equipment_weights.groups();
void sample_equipment_weights(const TargetSet& observed) {
    equipment_weights.sample(++fixture_frame, observed);
}
const FrameRecords& frame_records() {
    return *equipment_weights.samples(fixture_frame);
}

// Simulate removal before replacing a test installation. The next API refresh
// resolves the still-equipped model against the new directory.
void remove_fixture_wear(unsigned part) {
    if (!equipment_catalogue(part).snapshot.player) return;
    revoke_wear(part);
    mhwi::equipment::SlotChange empty;
    publish_wear(part, empty, {});
}
void remove_fixture_wears() {
    for (unsigned part = 0; part < MHWI_EQUIPMENT_SLOTS; ++part) remove_fixture_wear(part);
}
}

