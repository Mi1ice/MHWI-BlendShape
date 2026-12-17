#include "equipment_api_host.h"

using mhwi::equipment::Entry;
int main() {
    constexpr Address first = fixture_manager + 0x48, last = first + 23 * 0x740;
    constexpr Address other = 0x270000, area = 0x800000, title = 0x810000;
    MHWI_CharacterSnapshot snapshot{};
    snapshot.target_id = 99;
    assert(!MHWI_GetCharacterSnapshot(nullptr));
    assert(!MHWI_GetCharacterSnapshot(&snapshot) && snapshot.target_id == 99);
    init_player();
    assert(MHWI_GetCharacterSnapshot(&snapshot) && snapshot.target_id && snapshot.player_address == player);
    const auto initial = snapshot.target_id;
    for (unsigned part = 0; part < MHWI_EQUIPMENT_SLOTS; ++part)
        assert(!snapshot.wear[part] && !snapshot.equipment[part].generation);
    equip(0x400000, "body", {1});
    equip(0x500000, "arms", {1}, MHWI_ARMS);
    MHWI_EquipmentInfo info{};
    auto selected = [&] { return MHWI_EquipmentAt(MHWI_BODY, &info) != 0; };
    assert(selected());
    const auto original = info.generation;
    assert(MHWI_GetCharacterSnapshot(&snapshot) && snapshot.target_id == initial);
    assert(snapshot.equipment[MHWI_BODY].generation == original);
    assert(snapshot.wear[MHWI_ARMS] && snapshot.wear[MHWI_ARMS] ==
           MHWI_EquipmentWear(snapshot.equipment[MHWI_ARMS].generation));
    put(base + 0x51c42b8, area);
    put(area, base + 0x33f8078);
    put(area + 0x803c, 1u);
    put(area + 0x8048, title);
    put(title, base + 0x1234);
    assert(selected() && info.generation == original);
    memory.erase(fixture_manager + 0xae40);
    assert(!selected());
    put(fixture_manager + 0xae40, Address{0});
    assert(!selected());
    put(first, Entry{0, -1, 0, player});
    assert(!selected());
    put(player + 0x12600, Address{0});
    assert(selected() && !MHWI_EquipmentWear(original));
    put(last, Entry{0, 0, -1, other});
    assert(selected());
    put(first, Entry{0, 0, -1, 0});
    put(last, Entry{0, 0, -1, player});
    assert(!selected());
    put(first, Entry{0, -1, -1, 0});
    assert(selected());
    const auto game = info.generation;
    assert(MHWI_GetCharacterSnapshot(&snapshot) && snapshot.target_id != initial);
    const auto game_id = snapshot.target_id;
    std::puts("PASS default unknown scene, zero master, first match, null, failed reads and slot 24");

    put(title, base + 0x2f108b0);
    // aTitle selects the preview even before any menu is available.
    assert(selected() && !MHWI_EquipmentWear(game));
    assert(MHWI_GetCharacterSnapshot(&snapshot) && snapshot.target_id != game_id);
    const auto save = snapshot;
    auto unchanged = [&] {
        assert(MHWI_GetCharacterSnapshot(&snapshot));
        assert(snapshot.target_id == save.target_id && snapshot.player_address == save.player_address);
        for (unsigned part = 0; part < MHWI_EQUIPMENT_SLOTS; ++part) {
            assert(snapshot.wear[part] == save.wear[part]);
            assert(snapshot.equipment[part].generation == save.equipment[part].generation);
        }
    };
    for (unsigned mode : {8u, 15u, 16u, 8u, 21u, 24u, 6u, 8u, 16u, 17u}) {
        put(title + 0x74, mode);
        unchanged();
    }
    change_on_read = fixture_bridge + 0x170;
    change_address = title + 0x74;
    unchanged();
    std::puts("PASS title preview retains target, wear and handles through menu changes");

    put(first, Entry{1, 1, -1, other});
    put(other, base + 0x34a6d18);
    put(other + 12, uint8_t{8});
    put(other + 0x12600, Address{1});
    put(other + 0x14, 2u);
    assert(!selected());
    put(other + 0x14, 0u);
    put(player + 0x14, 0u);
    assert(!selected());
    put(player + 0x14, 2u);
    put(fixture_manager + 0xae40, Address{1});
    assert(selected());
    put(first, Entry{0, 1, -1, player});
    assert(!selected());
    put(first, Entry{1, 1, -1, other});
    memory.erase(other + 12);
    assert(!selected());
    put(other + 12, uint8_t{8});
    assert(selected());
    put(fixture_manager + 0xae40, Address{0});
    const auto old = info.generation;
    change_on_read = fixture_bridge + 0x170;
    change_address = player + 0x14;
    assert(!selected() && !catalogue.snapshot.player && !attachments[0].snapshot.player);
    put(player + 0x14, 2u);
    assert(selected() && !MHWI_EquipmentWear(old));
    change_on_read = fixture_bridge + 0x170;
    change_address = area + 0x803c;
    assert(!selected() && !catalogue.snapshot.player && !attachments[0].snapshot.player);
    put(area + 0x803c, 1u);
    assert(MHWI_GetCharacterSnapshot(&snapshot));
    const auto prior = snapshot;
    put(other + 0x14, 2u);
    put(player + 0x14, 0u);
    put(other + 0x126c8, fixture_bridge);
    put(fixture_bridge + 0x60, other);
    put(fixture_bridge + 0xf0, other);
    put(other + 0x2a0, Address{0x400000});
    assert(MHWI_GetCharacterSnapshot(&snapshot) && snapshot.target_id != prior.target_id &&
           snapshot.player_address == other && snapshot.wear[0] && snapshot.wear[1]);
    assert(snapshot.wear[0] != prior.wear[0] && snapshot.wear[1] != prior.wear[1]);
    assert(!MHWI_EquipmentWear(prior.equipment[1].generation));
    const MHWI_EquipmentWrite stale{prior.equipment[0].generation, 0, 0, .5f};
    assert(MHWI_SetEquipmentKeys(&stale, 1, nullptr) == MHWI_GROUP_STALE);
    std::puts("PASS snapshot, empty slots, new owner with shared resources and stale write");
    std::puts("PASS unique Draw, conflicts and player or stack changes during refresh");

    // Returning to the same registered object after a gap starts a new selection.
    const auto active = snapshot;
    put(fixture_manager + 0xae40, Address{1});
    put(other + 0x14, 0u);
    assert(!MHWI_GetCharacterSnapshot(&snapshot));
    put(other + 0x14, 2u);
    assert(MHWI_GetCharacterSnapshot(&snapshot) && snapshot.target_id != active.target_id);
    assert(!MHWI_EquipmentWear(active.equipment[0].generation));
    const auto resumed = snapshot;
    put(first, Entry{1, 1, 0, other});
    assert(MHWI_GetCharacterSnapshot(&snapshot) && snapshot.target_id != resumed.target_id);
    const auto registered = snapshot;
    put(area + 0x8048, Address{0x820000});
    put(0x820000, base + 0x2f108b0);
    assert(MHWI_GetCharacterSnapshot(&snapshot) && snapshot.target_id != registered.target_id);
    std::puts("PASS same address after cancellation, registration change and title replacement");

    // A null master registration does not displace a valid title preview.
    const auto preview = snapshot;
    put(last, Entry{0, 0, -1, 0});
    put(fixture_manager + 0xae40, Address{0});
    assert(MHWI_GetCharacterSnapshot(&snapshot) && snapshot.target_id == preview.target_id);
    put(0x820000, base + 0x2f101c0);
    assert(!MHWI_GetCharacterSnapshot(&snapshot) && !MHWI_EquipmentWear(preview.equipment[0].generation));
    put(last, Entry{0, 0, -1, player});
    assert(MHWI_GetCharacterSnapshot(&snapshot) && snapshot.player_address == player &&
           snapshot.target_id != preview.target_id);
    std::puts("PASS title exit releases old Draw and returns to zero master");
}
