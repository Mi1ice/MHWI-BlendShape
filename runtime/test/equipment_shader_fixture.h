#pragma once
#include "../src/equipment_draw_pipeline.h"
#include "../src/equipment_shape_file.h"
#include <cassert>
#include <iterator>

namespace shader_fixture {
using Pass = mhwi::EquipmentDrawPass;
using Family = mhwi::ShaderFamily;
struct Case { const char* hash; Pass pass; Family family; bool writes; UINT rt; };
constexpr Case standard_depth{"97f11785616394f89bf621f62058deaa5393fd962d43ba938eee18a6e5d16b4e",
                              Pass::depth,Family::standard,true,0};
constexpr Case standard_color{"819ee0d4a8c60f303639655a19a260881c1f4d932f66bb8d0c8d14817e31df7f",
                              Pass::color,Family::standard,false,6};
constexpr Case standard_forward{standard_color.hash,Pass::forward,Family::equipment_vertices,true,3};
constexpr Case face_forward{"73947563aa5781b5b0428fe99e012c74a84bd8e3e020979f5862c15d9971eab9",
                            Pass::forward,Family::equipment_vertices,true,3};
constexpr Case stocking_forward{"426bcd8b408254a8abce7436f0ca9f26ca9be9efcf70785c76d1189adc47665d",
                                Pass::forward,Family::equipment_vertices,false,3};
constexpr Case demon_forward{"6644448813a2395a9dbe8e326170b211d9916795ad413aa47115c3943ecd71d2",
                            Pass::forward,Family::equipment_vertices,true,3};

struct InputOffsets { UINT weight1, joint0, joint1, color; };

struct Pair {
    const char* id;
    Case passes[2];
    InputOffsets offsets;
    bool require_verified_root{};
};

constexpr Pair pairs[] = {
    {"S01", {
        {"f3e1c1fe138f971916fb7d2711ac9373070f9b37181f9fca4bd9f1c541522c45",Pass::depth,Family::equipment_vertices,true,0},
        {"8aaab2beab621faaea4911b18b86020a941aa1dc5af2a5b712786c957edd401d",Pass::color,Family::equipment_vertices,false,6}
    }, {28, 32, 36, 40}},
    {"S08", {
        {"461319b09357388ce9c43dee642edcdcfca2569832b4eed4c2ed1ca76581d664",Pass::depth,Family::equipment_vertices,true,0},
        {"ecb93f3cd5c9135846d51b220dcb191d7cdb0cbc0522f9e5c2cae31354b981f0",Pass::color,Family::equipment_vertices,false,6}
    }, {28, 32, 36, 0}},
    {"S03", {
        {"efbc6b8ab5c5b1983be105b1632658419c10b4e5f314ec36befa52e92c17266b",Pass::depth,Family::equipment_vertices,true,0},
        {"c76e446a9900006f8c8f14a00ca456cc0b2e313704519dcb659e08d314baa526",Pass::color,Family::equipment_vertices,false,6}
    }, {0, 28, 0, 32}},
    {"S13", {
        {"5ba57fa000c28d4eeaf37f4d09cbe9f3f76d5ca55f735d9a6c9af6645e6c98e3",Pass::depth,Family::equipment_vertices,true,0},
        {"2b367c9568f287d08f3c67330d67b19ab892ad963170e992191cdfa556eeaf40",Pass::color,Family::equipment_vertices,false,6}
    }, {0, 28, 0, 0}},
    {"S05", {
        {"f36bf4df74f148e820d44ad5c2c323b9d7752c326d94c7fdd376ae64946e54b3",Pass::depth,Family::leg,true,0},
        {"8c2159e60d72fc0b4406e9fe988d58660697b7cf98c99b634ff17fee39f1bedc",Pass::color,Family::equipment_vertices,false,6}
    }, {28, 32, 36, 0}, true},
    {"S10", {
        {"ff9cc162b1803810e4f58c85ce37e27132eb50448071452f574acb6ca9606741",Pass::depth,Family::leg,true,0},
        {"a61e1243599d2f9ba61fccf705f1b950e09515d45a935c2e169e7e159ae405b6",Pass::color,Family::equipment_vertices,false,6}
    }, {0, 28, 0, 0}, true},
};

inline std::vector<unsigned char> read_shader(const std::filesystem::path& dir, const char* hash) {
    std::ifstream file(dir / (std::string(hash) + ".dxbc"), std::ios::binary);
    std::vector<unsigned char> bytes(std::istreambuf_iterator<char>(file), {});
    if (bytes.empty() || mhwi::equipment::sha256(bytes.data(),bytes.size()) != hash)
        throw std::runtime_error(std::string("missing or mismatched local VS ") + hash);
    return bytes;
}

inline D3D12_GRAPHICS_PIPELINE_STATE_DESC descriptor(const Case& c, const std::vector<unsigned char>& bytes) {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.VS = {bytes.data(),bytes.size()};
    desc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    desc.DepthStencilState.DepthEnable = TRUE;
    desc.DepthStencilState.DepthWriteMask = c.writes ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    desc.DepthStencilState.DepthFunc = c.pass == Pass::color ? D3D12_COMPARISON_FUNC_EQUAL : D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    desc.NumRenderTargets = c.rt;
    return desc;
}

} // namespace shader_fixture
