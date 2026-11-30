#pragma once

#include <d3d12.h>
#include <wrl/client.h>
#include <cstdint>
#include <optional>

namespace mhwi {

// Run once with the serialized bytes supplied to CreateRootSignature.
inline std::optional<UINT> vertex_cbv_parameter(const void* bytes, SIZE_T length, UINT shader_register) {
    if (!bytes || !length) return std::nullopt;
    Microsoft::WRL::ComPtr<ID3D12VersionedRootSignatureDeserializer> reader;
    if (FAILED(D3D12CreateVersionedRootSignatureDeserializer(bytes, length, IID_PPV_ARGS(&reader))))
        return std::nullopt;
    const D3D12_VERSIONED_ROOT_SIGNATURE_DESC* versioned = nullptr;
    if (FAILED(reader->GetRootSignatureDescAtVersion(D3D_ROOT_SIGNATURE_VERSION_1_0, &versioned)))
        return std::nullopt;
    const auto& desc = versioned->Desc_1_0;
    if (desc.Flags & D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS) return std::nullopt;
    for (UINT i = 0; i < desc.NumParameters; ++i) {
        const auto& param = desc.pParameters[i];
        if (param.ShaderVisibility != D3D12_SHADER_VISIBILITY_VERTEX &&
            param.ShaderVisibility != D3D12_SHADER_VISIBILITY_ALL) continue;
        if (param.ParameterType == D3D12_ROOT_PARAMETER_TYPE_CBV &&
            param.Descriptor.ShaderRegister == shader_register && param.Descriptor.RegisterSpace == 0) return i;
    }
    return std::nullopt;
}

inline std::optional<UINT> vertex_b1_parameter(const void* bytes, SIZE_T length) {
    return vertex_cbv_parameter(bytes, length, 1);
}

enum class B1State { unknown, unwritten, explicit_null, bound };
struct B1Binding {
    B1State state = B1State::unknown;
    D3D12_GPU_VIRTUAL_ADDRESS address = 0;
};

// One instance per direct command list. Identity is the live root-signature
// object (or its resource ID in a recorded stream), not a hash of its layout.
class VertexB1 {
public:
    void reset() { // Successful Reset, ClearState, or start of a new direct list.
        *this = VertexB1{};
        signature_ = 0;
    }
    void lose_history() { *this = VertexB1{}; } // e.g. unobserved bundle/indirect commands
    void set_signature(std::uintptr_t identity, std::optional<UINT> parameter) {
        if (signature_ == identity) return;
        binding_ = {signature_.has_value() && parameter ? B1State::unwritten : B1State::unknown, 0};
        signature_ = identity;
        parameter_ = parameter;
    }
    void set_cbv(UINT index, D3D12_GPU_VIRTUAL_ADDRESS address) {
        if (parameter_ == index)
            binding_ = {address ? B1State::bound : B1State::explicit_null, address};
    }
    B1Binding binding() const { return binding_; }

private:
    std::optional<std::uintptr_t> signature_;
    std::optional<UINT> parameter_;
    B1Binding binding_;
};

} // namespace mhwi
