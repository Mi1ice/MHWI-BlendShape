// Compare every parsed key (including implicit zeros) with the Blender float32 references.
#include "../src/equipment_shape_file.h"
#include <cassert>

int wmain(int argc, wchar_t** argv) {
    assert(argc >= 3);
    mhwi::equipment::Catalogue catalogue;
    for (int i = 2; i < argc; ++i) {
        std::filesystem::path file(argv[i]);
        const auto& mesh = mhwi::equipment::load(catalogue, file, argv[1]);
        std::ifstream reference(file.replace_extension(".f32"), std::ios::binary);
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
