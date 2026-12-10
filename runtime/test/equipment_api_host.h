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
#include "../src/model_bone_range.h"
#include "../src/observer_log.h"

namespace {
std::atomic<bool> equipment_reader_ready{true}, runtime_ready{true};
#include "../src/equipped_meshes.inc"
#include "../src/weight_override.inc"
unsigned long long frame = 0;
std::mutex state_mutex;
mhwi::equipment::EquippedSlotCatalogue catalogue;
struct Pair { unsigned part; };
std::map<unsigned, std::weak_ptr<Pair>> pending;
}
#include "../src/equipment_files.inc"
#include "load_fixture_file.h"
#include "../src/equipment_api.inc"

