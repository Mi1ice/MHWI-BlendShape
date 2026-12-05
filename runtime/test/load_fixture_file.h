#pragma once
#include <cassert>

// Set up one target for API/draw tests. Directory conflicts are exercised by equipment_pairing_host.
namespace {
bool load_fixture_file(const std::filesystem::path& file) {
    using namespace mhwi::equipment;
    mhwi::author::Charge charge;
    Submesh target{};
    TargetId id;
    char reason[256]{};
    const int result = installed_equipment.read(file, target, id, reason, {}, &charge);
    if (result != MHWI_PREVIEW_LOADED) {
        const uint32_t status = result == MHWI_PREVIEW_RETAINED_UNREADABLE ? MHWI_DATA_UNREADABLE :
            result == MHWI_PREVIEW_RETAINED_BASE_MISMATCH ? MHWI_DATA_BASE_MISMATCH : MHWI_DATA_INVALID;
        file_errors.push_back({file.u8string(), status, {id}, reason});
        return false;
    }
    assert(!installed_equipment.previews.count(id));
    mhwi::author::Charge registration;
    registration.add(registration_bytes(file, id.first), "registration metadata");
    register_equipment_file(file, target, id, charge, registration);
    return true;
}
}
