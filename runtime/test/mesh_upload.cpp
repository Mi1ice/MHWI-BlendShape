#include "../src/mesh_upload.h"
#include "../src/vertex_cbv_bindings.h"

#include <cassert>
#include <cstdio>
#include <fstream>

using Microsoft::WRL::ComPtr;

void check_vertex_b1() {
    D3D12_ROOT_PARAMETER cbv{};
    cbv.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    cbv.Descriptor.ShaderRegister = 1;
    cbv.ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    D3D12_ROOT_SIGNATURE_DESC layout{};
    layout.NumParameters = 1;
    layout.pParameters = &cbv;
    ComPtr<ID3DBlob> bytes;
    assert(SUCCEEDED(D3D12SerializeRootSignature(&layout, D3D_ROOT_SIGNATURE_VERSION_1, &bytes, nullptr)));
    const auto slot = mhwi::vertex_b1_parameter(bytes->GetBufferPointer(), bytes->GetBufferSize());
    assert(slot == 0u);
    assert(!mhwi::vertex_cbv_parameter(bytes->GetBufferPointer(), bytes->GetBufferSize(), 3));
    mhwi::VertexB1 binding;
    binding.reset();
    binding.set_signature(1, slot);
    assert(binding.binding().state == mhwi::B1State::unwritten);
    binding.set_cbv(1, 256);
    assert(binding.binding().state == mhwi::B1State::unwritten);
    binding.set_cbv(0, 256);
    binding.set_signature(1, slot);
    assert(binding.binding().state == mhwi::B1State::bound && binding.binding().address == 256);
    binding.set_cbv(0, 0);
    assert(binding.binding().state == mhwi::B1State::explicit_null);
    binding.set_signature(2, slot);
    assert(binding.binding().state == mhwi::B1State::unwritten);
    binding.lose_history();
    assert(binding.binding().state == mhwi::B1State::unknown);
}

void check_upload(ID3D12Device* device, std::ifstream& original, UINT64 source_start,
                  UINT64 size, std::size_t changed_byte) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = size;
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    mhwi::MeshUpload upload{};
    upload.size = size;
    assert(SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&upload.source))));
    void* memory = nullptr;
    const D3D12_RANGE read_none{0, 0};
    assert(SUCCEEDED(upload.source->Map(0, &read_none, &memory)));
    auto* bytes = static_cast<char*>(memory);
    original.seekg(static_cast<std::streamoff>(source_start));
    assert(original.read(bytes, static_cast<std::streamsize>(size)));
    upload.destination = upload.source;
    upload.proof = std::make_shared<mhwi::VerifiedMeshStream>();
    assert(mhwi::is_mesh_buffer(desc));
    assert(mhwi::verify_record_copy(upload));
    bytes[changed_byte] ^= 1;
    assert(!mhwi::verify_record_copy(upload));
    const D3D12_RANGE modified{0, size};
    upload.source->Unmap(0, &modified);
}

int main(int argc, char** argv) {
    check_vertex_b1();
    assert(argc == 2);
    std::ifstream original(argv[1], std::ios::binary);
    assert(original);
    ComPtr<ID3D12Device> device;
    assert(SUCCEEDED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))));
    const std::vector<unsigned char> raw{std::istreambuf_iterator<char>{original}, {}};
    mhwi::draw_geometry.push_back(mhwi::equipment::geometry_at(raw, 0));
    // The stock chainmail MOD3 contains the same leading data as the runtime upload.
    check_upload(device.Get(), original, 29076, 362048, 4375 * 32 + 8);
    check_upload(device.Get(), original, 391124, 81240, 17051 * 2);

    const auto first = Microsoft::WRL::Make<mhwi::MeshResourceMarker>();
    const auto second = Microsoft::WRL::Make<mhwi::MeshResourceMarker>();
    ComPtr<ID3D12Fence> complete;
    assert(SUCCEEDED(device->CreateFence(1, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&complete))));
    first->proof->completion = second->proof->completion = complete;
    const mhwi::MeshBinding first_draw{first->proof, 0};
    const mhwi::MeshBinding second_draw{second->proof, 0};
    assert(first_draw.current() && second_draw.current());
    ++first->proof->generation;
    assert(!first_draw.current() && second_draw.current());
    const mhwi::MeshBinding replacement{first->proof, first->proof->generation};
    ComPtr<ID3D12Fence> uploading;
    assert(SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&uploading))));
    first->proof->completion = uploading;
    assert(!replacement.current() && second_draw.current());
    assert(SUCCEEDED(uploading->Signal(1)));
    assert(replacement.current() && !first_draw.current() && second_draw.current());
    first->proof->completion.Reset();
    assert(!replacement.current() && second_draw.current());
    std::puts("PASS upload replacement requires matching generation and completion");
}
