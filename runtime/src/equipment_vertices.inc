// Each lease survives both command-list recording and the queue fence.
struct EquipmentVertexSlot {
    ComPtr<ID3D12Resource> buffer;
    unsigned char* bytes{};
    size_t capacity{};
};
std::array<EquipmentVertexSlot, weight_slots> equipment_vertices;

bool write_equipment_vertices(unsigned slot, const std::vector<unsigned char>& source, unsigned stride,
                              const std::vector<mhwi::ShapeKeyData>& keys, const std::vector<float>& values,
                              size_t prefix) {
    auto& dst = equipment_vertices[slot];
    const auto size = prefix + source.size();
    if (size > dst.capacity) {
        ComPtr<ID3D12Device> device;
        ComPtr<ID3D12Resource> buffer;
        void* mapped = nullptr;
        const D3D12_RANGE no_reads{};
        if (FAILED(predicates->GetDevice(IID_PPV_ARGS(&device))) ||
            !create_buffer(device.Get(), size, D3D12_HEAP_TYPE_UPLOAD,
                           D3D12_RESOURCE_STATE_GENERIC_READ, buffer) ||
            FAILED(buffer->Map(0, &no_reads, &mapped))) return false;
        dst = {std::move(buffer), static_cast<unsigned char*>(mapped), size};
    }
    auto* record = dst.bytes + prefix;
    std::memcpy(record, source.data(), source.size());
    const auto active = [](float weight) { return weight != 0.f; };
    const auto first = std::find_if(values.begin(), values.end(), active);
    if (first == values.end()) return true;
    const size_t begin_key = first - values.begin();
    const size_t end_key = std::find_if(values.rbegin(), values.rend(), active).base() - values.begin();
    for (size_t i = 0; i < source.size() / stride; ++i) {
        std::array<float, 3> delta{};
        for (size_t k = begin_key; k < end_key; ++k) {
            const auto& offset = keys[k].offset_at(i);
            for (size_t axis = 0; axis < 3; ++axis) delta[axis] += values[k] * offset[axis];
        }
        if (delta == std::array<float, 3>{}) continue;
        std::array<float, 3> position;
        std::memcpy(position.data(), source.data() + i * stride, sizeof(position));
        for (size_t axis = 0; axis < 3; ++axis) position[axis] += delta[axis];
        std::memcpy(record + i * stride, position.data(), sizeof(position));
    }
    return true;
}
