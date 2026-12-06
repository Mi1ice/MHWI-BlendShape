#pragma once
#include "../src/equipment_shape_file.h"
#include <cassert>

// Test-only writers allow each regression to change one block on disk.
using FixtureBlocks = std::map<unsigned, std::string>;
inline std::string fixture_container(const FixtureBlocks& blocks) {
    std::string data = "MHWI_EQUIPMENT_V4 00000000000000000000000000000000 " + std::to_string(blocks.size()) + "\n";
    for (auto& [ordinal, body] : blocks)
        data += std::to_string(ordinal) + " " + std::to_string(body.size()) + "\n";
    for (auto& entry : blocks) data += entry.second;
    return data;
}
inline FixtureBlocks fixture_blocks(const std::filesystem::path& file) {
    auto input = mhwi::equipment::open_shape(file);
    auto index = mhwi::equipment::read_directory_index(input);
    FixtureBlocks blocks;
    for (auto& block : index.blocks) {
        auto& body = blocks[block.ordinal];
        body.resize(block.length);
        input.seekg(block.offset);
        assert(input.read(body.data(),block.length));
    }
    return blocks;
}
inline void write_fixture(const std::filesystem::path& file, const FixtureBlocks& blocks) {
    std::ofstream output(file,std::ios::binary);
    assert(output << fixture_container(blocks));
}
