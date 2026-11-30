#pragma once
#include <cassert>

// Set up one target for API/draw tests. Directory conflicts are exercised by equipment_pairing_host.
namespace {
bool load_fixture_file(const std::filesystem::path& file) {
    using namespace mhwi::equipment;
    Submesh target{};
    TargetId id;
    std::string reason;
    const int result = installed_equipment.read(file, target, id, reason);
    if (result != MHWI_PREVIEW_LOADED) {
        const uint32_t status = result == MHWI_PREVIEW_RETAINED_UNREADABLE ? MHWI_DATA_UNREADABLE :
            result == MHWI_PREVIEW_RETAINED_BASE_MISMATCH ? MHWI_DATA_BASE_MISMATCH : MHWI_DATA_INVALID;
        file_errors.push_back({file.u8string(), status, {id}, reason});
        return false;
    }
    assert(!installed_equipment.previews.count(id));
    register_equipment_file(file, std::move(target), id);
    return true;
}
}
