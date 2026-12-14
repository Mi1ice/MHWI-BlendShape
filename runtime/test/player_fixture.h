#pragma once
#include <windows.h>
#include <map>
#include "../src/equipped_slot.h"

namespace {
using mhwi::equipment::Address;
std::map<Address, std::vector<unsigned char>> memory;
template<class T> void put(Address address, const T& value) {
    const auto* data = reinterpret_cast<const unsigned char*>(&value);
    memory[address] = {data, data + sizeof(T)};
}
Address change_on_read{}, change_address{};
template<class T> bool read_value(Address address, T& value) {
    if (change_on_read && address == change_on_read) {
        change_on_read = 0;
        put(change_address, 0u);
    }
    const auto it = memory.find(address);
    if (it == memory.end() || it->second.size() != sizeof(T)) return false;
    std::memcpy(&value, it->second.data(), sizeof(T));
    return true;
}
const Address base = reinterpret_cast<Address>(GetModuleHandleW(nullptr));
constexpr Address fixture_manager = 0x100000, player = 0x200000, fixture_bridge = 0x300000;
void equip(Address model, const char* path, const std::vector<uint16_t>& masks, unsigned part = 0) {
    const Address owner = 0x300000 + part * 0x10000;
    if (part) {
        constexpr Address offsets[] = {0, 0x170, 0x1f0, 0x70, 0x270};
        put(fixture_bridge + offsets[part], owner);
        put(owner, base + 0x34a7560);
        put(owner + 0x2a0, model);
    } else {
        put(player + 0x2a0, model);
        put(fixture_bridge + 0x480, model);
    }
    put(model, base + 0x3507a18);
    std::array<char, 80> name{};
    strcpy_s(name.data(), name.size(), path);
    put(model + 0xc, name);
    put(model + 0xc8, model + 0x1000);
    put(model + 0xd0, static_cast<unsigned>(masks.size()));
    put(model + 0x110, model + 0x2000);
    for (unsigned i = 0; i < masks.size(); ++i) put(model + 0x1000 + 80 * i + 8, masks[i]);
}

void init_player() {
    put(base + 0x500eca0, fixture_manager);
    put(fixture_manager, base + 0x33fe5b0);
    put(fixture_manager + 0xae40, Address{0x900000});
    for (unsigned i = 1; i < 24; ++i)
        put(fixture_manager + 0x48 + i * 0x740, mhwi::equipment::Entry{0, -1, -1, 0});
    put(player + 0x12600, Address{0x900000});
    put(player + 0x14, 2u);
    put(fixture_manager + 0x48, mhwi::equipment::Entry{0x900000, 1, -1, player});
    put(player, base + 0x34a6d18);
    put(player + 0xc, static_cast<unsigned char>(2));
    put(player + 0x126c8, fixture_bridge);
    put(fixture_bridge, base + 0x324a830);
    put(fixture_bridge + 0x60, player);
    put(fixture_bridge + 0xf0, player);
}
}
