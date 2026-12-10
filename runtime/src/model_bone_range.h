#pragma once
#include <cstdint>

namespace mhwi::equipment {
struct ModelBoneRange {
    uintptr_t records{};
    uint32_t count{};

    bool operator==(const ModelBoneRange& other) const {
        return records == other.records && count == other.count;
    }
};

constexpr uint32_t model_bone_record_bytes = 24;
constexpr uint32_t model_bone_mapping_bytes = 512;

// Build 15539686 rModel. The count also determines the spacing of the two
// matrix arrays. Require both observations before reading the record span.
template<class Read> ModelBoneRange read_model_bone_range(Read read, uintptr_t model) {
    ModelBoneRange range;
    uintptr_t local{}, world{};
    if (!model || !read(model + 0xa8, range.records) || !range.records ||
        !read(model + 0xb0, range.count) || !range.count || range.count > 255 ||
        !read(model + 0xb8, local) || !local || !read(model + 0xc0, world) ||
        world <= local || world - local != 0x60 + 64u * range.count) return {};
    return range;
}
}
