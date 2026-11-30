// Time the CPU side of writing an already allocated upload buffer.
#include "../src/equipment_runtime.cpp"
#include <chrono>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) {
        std::cerr << "usage: equipment_vertex_bench <installed chainmail fixture root> [output.bin]\n";
        return 2;
    }
    using namespace mhwi::equipment;
    const std::filesystem::path root = std::filesystem::absolute(argv[1]);
    Catalogue assets;
    const auto& mesh = load(assets, root / "pl/f_equip/pl014_0000/body/mod/f_body014_0000-lod0-0.mhwishape", root);
    if (mesh.keys.size() != 2 || mesh.keys[0].name != "up" || mesh.keys[1].name != "patch")
        throw std::runtime_error("expected the stock chainmail up/patch fixture");
    const auto model = read_model(root, mesh.model);
    const auto& g = mesh.geometry;
    const auto* start = model.data() + field<uint64_t>(model.data() + 80) + g.vertex_data_offset_bytes;
    const std::vector<unsigned char> source(start, start + size_t(g.vertices) * g.stride);
    ComPtr<ID3D12Device> device;
    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))) ||
        !initialize_weights(device.Get())) throw std::runtime_error("D3D12 setup failed");

    std::ofstream dump;
    if (argc == 3) {
        dump.exceptions(std::ios::failbit | std::ios::badbit);
        dump.open(argv[2], std::ios::binary);
    }
    std::cout << "up,patch,us_per_write,sha256\n";
    for (const std::vector<float>& weights : std::vector<std::vector<float>>{
             {0, 0}, {.5f, 0}, {0, .75f}, {.5f, .75f}}) {
        auto write = [&] {
            if (!write_equipment_vertices(0, source, g.stride, mesh.keys, weights, 0))
                throw std::runtime_error("upload write failed");
        };
        for (int i = 0; i < 128; ++i) write();
        constexpr int writes = 2048;
        const auto begin = std::chrono::steady_clock::now();
        for (int i = 0; i < writes; ++i) write();
        const auto elapsed = std::chrono::steady_clock::now() - begin;
        const auto us = std::chrono::duration<double, std::micro>(elapsed).count() / writes;
        std::cout << weights[0] << ',' << weights[1] << ',' << us << ','
                  << sha256(equipment_vertices[0].bytes, source.size()) << '\n';
        if (dump.is_open())
            dump.write(reinterpret_cast<const char*>(equipment_vertices[0].bytes), source.size());
    }
}
