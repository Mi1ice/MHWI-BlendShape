mhwi::equipment::EquippedSlotCatalogue catalogue;
mhwi::equipment::InstalledEquipment installed_equipment;
std::array<mhwi::equipment::EquippedSlotCatalogue, MHWI_EQUIPMENT_SLOTS - 1> attachments;

using DrawTarget = std::pair<unsigned, unsigned>; // part, LOD 0 ordinal
using TargetSet = std::set<DrawTarget>;
mhwi::equipment::Character current_character{};
uint64_t character_generation{};

mhwi::equipment::EquippedSlotCatalogue& mutable_slot(unsigned part) {
    return part ? attachments[part - 1] : catalogue;
}
const mhwi::equipment::EquippedSlotCatalogue& equipment_catalogue(unsigned part) {
    return mutable_slot(part);
}
inline mhwi::equipment::Address equipment_owner(unsigned part) {
    const auto& slot = equipment_catalogue(part);
    return part ? slot.snapshot.owner : slot.snapshot.player;
}

uint64_t equipment_selection(unsigned part) {
    const auto& slot = equipment_catalogue(part);
    const auto selection = slot.generation + slot.reloads;
    return selection * MHWI_EQUIPMENT_SLOTS + part;
}
bool equipment_info(unsigned part, MHWI_EquipmentInfo& info) {
    const auto& slot = equipment_catalogue(part);
    if (!slot.snapshot.player) return false;
    info = {equipment_selection(part), static_cast<uint32_t>(slot.records.size()), {}};
    const auto path = mhwi::equipment::wear_model_path(slot.snapshot);
    std::memcpy(info.model_path, path.bytes.data(), path.view().size()+1);
    return true;
}
uint64_t equipment_wear(unsigned part) {
    return equipment_catalogue(part).generation * MHWI_EQUIPMENT_SLOTS + part;
}
int current_equipment_mesh(uint64_t handle, uint32_t mesh, uint32_t& key_count) {
    const auto part = static_cast<unsigned>(handle % MHWI_EQUIPMENT_SLOTS);
    const auto& slot = equipment_catalogue(part);
    if (!slot.snapshot.player || handle != equipment_selection(part)) return MHWI_GROUP_STALE;
    if (mesh >= slot.records.size()) return MHWI_GROUP_REJECTED;
    if (const auto* preview = installed_equipment.find(slot, mesh, part)) {
        key_count = preview->data.geometry.record == slot.records[mesh] ? static_cast<uint32_t>(preview->data.keys.size()) : 0;
    } else key_count = 0;
    return MHWI_GROUP_ACCEPTED;
}

const mhwi::equipment::Preview* current_resource(DrawTarget target, uint64_t wear, uint64_t revision, size_t keys) {
    const auto [part, mesh] = target;
    const auto& slot = equipment_catalogue(part);
    if (slot.generation != wear) return nullptr;
    const auto* preview = installed_equipment.find(slot, mesh, part);
    if (!preview || preview->revision != revision || preview->data.keys.size() != keys ||
        preview->data.geometry.record != slot.records[mesh]) return nullptr;
    return preview;
}
#include "equipment_weights.inc"
