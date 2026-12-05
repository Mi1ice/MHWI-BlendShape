#pragma once

#include "shape_file.h"
#include "equipment_shape_file.h"

#include <windows.h>
#include <bcrypt.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <array>
#include <cstring>
#include <memory>
#include <list>

namespace mhwi {

// Built at discovery, before the resource hooks are installed. One upload may
// prove several records, including records from different same-size assets.
class GeometryRecords {
    // MSVC list allocates a sentinel. Keep it only while registration covers it.
    using Nodes = std::list<equipment::Geometry>;
    std::optional<Nodes> nodes;
public:
    size_t size() const noexcept { return nodes ? nodes->size() : 0; }
    Nodes::const_iterator begin() const noexcept { return nodes ? nodes->cbegin() : Nodes::const_iterator{}; }
    Nodes::const_iterator end() const noexcept { return nodes ? nodes->cend() : Nodes::const_iterator{}; }
    void push_back(const equipment::Geometry& geometry) {
        if (!nodes) nodes.emplace();
        try { nodes->push_back(geometry); }
        catch (...) {
            if (nodes->empty()) nodes.reset();
            throw;
        }
    }
    void pop_back() noexcept {
        nodes->pop_back();
        if (nodes->empty()) nodes.reset();
    }
    void clear() noexcept { nodes.reset(); }
};
inline GeometryRecords draw_geometry;

struct VerifiedMeshStream {
    D3D12_GPU_VIRTUAL_ADDRESS address = 0;
    UINT64 generation = 0;
    Microsoft::WRL::ComPtr<ID3D12Fence> completion;

    std::map<size_t, std::vector<unsigned char>> record_vertices;
    std::set<size_t> record_indices;
    bool ready() const { return completion && completion->GetCompletedValue() == 1; }
};

// The committed resource owns the marker. The address table does not keep the GPU allocation alive.
struct MeshResourceMarker final : Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IUnknown> {
    std::shared_ptr<VerifiedMeshStream> proof = std::make_shared<VerifiedMeshStream>();
};

struct MeshBinding {
    std::weak_ptr<VerifiedMeshStream> stream;
    UINT64 generation = 0;

    bool current() const {
        const auto proof = stream.lock();
        return proof && proof->generation == generation && proof->ready();
    }
};

struct MeshUpload {
    Microsoft::WRL::ComPtr<ID3D12Resource> destination;
    Microsoft::WRL::ComPtr<ID3D12Resource> source;
    std::shared_ptr<VerifiedMeshStream> proof;
    UINT64 destination_offset = 0;
    UINT64 source_offset = 0;
    UINT64 size = 0;
};

inline bool is_mesh_buffer(const D3D12_RESOURCE_DESC& desc) {
    return desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER && desc.Flags == D3D12_RESOURCE_FLAG_NONE &&
           std::any_of(draw_geometry.begin(), draw_geometry.end(), [&](const auto& g) {
               return desc.Width == g.vb_bytes || desc.Width == g.ib_bytes;
           });
}

inline bool digest_matches(const unsigned char* bytes, ULONG size, const char* expected) {
    unsigned char digest[32];
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<unsigned char*>(bytes), size,
                   digest, sizeof(digest)) < 0) return false;
    constexpr char hex[] = "0123456789abcdef";
    for (std::size_t i = 0; i < sizeof(digest); ++i) {
        if (hex[digest[i] >> 4] != expected[2*i] || hex[digest[i] & 15] != expected[2*i+1]) return false;
    }
    return true;
}

inline bool verify_record_uploads(VerifiedMeshStream& proof, const unsigned char* bytes, UINT64 size) {
    size_t ordinal = 0;
    for (const auto& g : draw_geometry) {
        const auto id = ordinal++;
        if (size == g.ib_bytes && digest_matches(bytes + UINT64(g.first_index)*2, g.indices*2, g.topology.c_str()))
            proof.record_indices.insert(id);
        if (size != g.vb_bytes) continue;
        const auto* first = bytes + g.vertex_data_offset_bytes;
        std::vector<unsigned char> positions(size_t(g.vertices)*12);
        for (size_t i = 0; i < g.vertices; ++i)
            std::memcpy(positions.data()+12*i, first+i*g.stride, 12);
        if (digest_matches(positions.data(), static_cast<ULONG>(positions.size()), g.positions.c_str()))
            proof.record_vertices[id].assign(first, first + size_t(g.vertices)*g.stride);
    }
    return !proof.record_vertices.empty() || !proof.record_indices.empty();
}

inline bool verify_record_copy(const MeshUpload& copy) {
    auto& proof = *copy.proof;
    proof.record_vertices.clear();
    proof.record_indices.clear();
    if (!copy.source || copy.destination_offset || copy.size != copy.destination->GetDesc().Width) return false;
    if (std::none_of(draw_geometry.begin(), draw_geometry.end(), [&](const auto& g) {
        return g.vb_bytes == copy.size || g.ib_bytes == copy.size;
    })) return false;
    D3D12_HEAP_PROPERTIES heap{};
    const auto desc = copy.source->GetDesc();
    if (desc.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER || copy.source_offset > desc.Width ||
        copy.size > desc.Width - copy.source_offset || FAILED(copy.source->GetHeapProperties(&heap, nullptr)) ||
        heap.Type != D3D12_HEAP_TYPE_UPLOAD) return false;
    const D3D12_RANGE range{copy.source_offset, copy.source_offset+copy.size};
    void* bytes{};
    if (FAILED(copy.source->Map(0, &range, &bytes))) return false;
    bool matches = false;
    try {
        matches = verify_record_uploads(proof, static_cast<const unsigned char*>(bytes)+copy.source_offset, copy.size);
    } catch (const std::bad_alloc&) {
        proof.record_vertices.clear();
        proof.record_indices.clear();
    }
    const D3D12_RANGE unchanged{};
    copy.source->Unmap(0, &unchanged);
    return matches;
}

// Express both IA bindings in resource-relative bytes. The replacement keeps
// the original draw arguments, including BaseVertexLocation and SV_VertexID.
struct RecordView {
    UINT64 vb_resource, ib_resource;
    UINT prefix;
};
inline std::optional<RecordView> record_view(const equipment::Geometry& g, D3D12_VERTEX_BUFFER_VIEW vb,
        D3D12_INDEX_BUFFER_VIEW ib, UINT count, UINT start, INT base_vertex) {
    const INT64 first = INT64(g.index_base) + base_vertex;
    if (first < 0 || count != g.indices || start > g.first_index || vb.StrideInBytes != g.stride ||
        ib.Format != DXGI_FORMAT_R16_UINT) return {};
    const UINT64 prefix = UINT64(first)*g.stride;
    if (prefix > g.vertex_data_offset_bytes || prefix + UINT64(g.vertices)*g.stride > vb.SizeInBytes ||
        (UINT64(start)+count)*2 > ib.SizeInBytes) return {};
    const auto vo = g.vertex_data_offset_bytes - prefix, io = UINT64(g.first_index-start)*2;
    if (vb.BufferLocation < vo || ib.BufferLocation < io ||
        vb.SizeInBytes > g.vb_bytes-vo || ib.SizeInBytes > g.ib_bytes-io) return {};
    return RecordView{vb.BufferLocation-vo, ib.BufferLocation-io, static_cast<UINT>(prefix)};
}

} // namespace mhwi
