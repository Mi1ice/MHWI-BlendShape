// index_packed_equipment EXTRACTED_CHUNK_ROOT > packed-equipment.txt
#include "../runtime/src/equipment_shape_file.h"
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    namespace fs = std::filesystem;
    using namespace mhwi::equipment;
    const fs::path root = argv[1];
    std::set<std::string> models;
    for (auto folder : {"pl/m_equip", "pl/f_equip"})
        for (const auto& entry : fs::recursive_directory_iterator(root / folder))
            if (entry.path().extension() == ".mod3" && entry.path().parent_path().filename() == "mod")
                models.insert(entry.path().lexically_relative(root).generic_string());
    for (const auto& model : models) {
        try { slot_for(model); } catch (const std::runtime_error&) { continue; }
        auto bytes = read_model(root, model);
        if (bytes.size() < 96) return 1;
        auto table = field<uint64_t>(bytes.data()+72);
        unsigned count = field<uint16_t>(bytes.data()+8);
        if (table > bytes.size() || count*80u > bytes.size()-table) return 1;
        std::ostringstream rows;
        unsigned ordinal = 0, available = 0;
        for (unsigned i = 0; i < count; ++i) {
            if (!(bytes[table+i*80+8] & 1)) continue;
            try {
                const auto g = geometry_at(bytes, ordinal);
                rows << ordinal << ' ' << g.record << ' ' << g.stride << ' ' << g.vertices << ' ' << g.indices
                     << ' ' << g.first_index << ' ' << g.index_base << ' ' << g.stream_offset << ' '
                     << g.vertices_before << ' ' << g.vertex_data_offset_bytes << ' ' << g.vb_bytes << ' ' << g.ib_bytes
                     << ' ' << g.positions << ' ' << g.topology << '\n';
                ++available;
            } catch (const std::runtime_error& e) {
                std::cerr << model << " LOD0/" << ordinal << ": " << e.what() << '\n';
            }
            ++ordinal;
        }
        std::cout << model << ' ' << sha256(bytes.data(), bytes.size()) << ' ' << available << '\n' << rows.str();
    }
    return std::cout ? 0 : 1;
}
