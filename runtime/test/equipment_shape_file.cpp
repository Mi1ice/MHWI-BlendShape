// Compare every parsed key (including implicit zeros) with the Blender float32 references.
#include "../src/equipment_shape_file.h"
#include <cassert>

int wmain(int argc, wchar_t** argv) {
    assert(argc >= 3);
    mhwi::equipment::Catalogue catalogue;
    const bool one = argc == 5 && std::wstring_view(argv[2]) == L"--block";
    for (int i = one ? 3 : 2; i < (one ? 4 : argc); ++i) {
        std::filesystem::path file(argv[i]);
        auto input = mhwi::equipment::open_shape(file);
        auto index = mhwi::equipment::read_directory_index(input);
        if (one) index.target(static_cast<unsigned>(std::stoul(argv[4])));
        for (const auto& block : index.blocks) {
            if (one && block.ordinal != std::stoul(argv[4])) continue;
            const auto& mesh = mhwi::equipment::load(catalogue, file, argv[1], block.ordinal);
            auto ref = file;
            ref.replace_extension();
            ref += "-lod0-" + std::to_string(block.ordinal) + ".f32";
            std::ifstream reference(ref, std::ios::binary);
            for (const auto& key : mesh.keys) {
                for (unsigned vertex = 0; vertex < mesh.geometry.vertices; ++vertex) {
                    std::array<float, 3> expected;
                    assert(reference.read(reinterpret_cast<char*>(expected.data()), sizeof(expected)));
                    assert(key.offset_at(vertex) == expected);
                }
            }
            assert(reference.peek() == std::char_traits<char>::eof());
        }
    }
}
