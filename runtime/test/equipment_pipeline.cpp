#include "equipment_shader_fixture.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <iostream>

using namespace shader_fixture;
constexpr Case legacy[] = {
    standard_depth, standard_color,
    {"54af841ca24872f26dd575daf2795ba1b1d4a71ab363fa87b916440cd2d546db",Pass::depth,Family::face,true,0},
    {"73947563aa5781b5b0428fe99e012c74a84bd8e3e020979f5862c15d9971eab9",Pass::color,Family::face,false,6},
    {"cc5407e7d9988b37c93a8ffda6bcd53bad1b0f6ca225d9a819f49f4e47a4f9af",Pass::depth,Family::leg,true,0},
    {"008d2bf6500320003a01dd20efe43241c93a2a3ce2466c928786424ecf74db50",Pass::color,Family::leg,false,6},
    {"deb3ab28b337e80d705c34a478de85c58f3aa223ce82d47db53ba6dc77b46306",Pass::depth,Family::equipment_vertices,true,0},
    {"b45776ade2bb42d9ca1747e01d25b0b4718baaf2ef4346321a556df8d4b809d9",Pass::color,Family::equipment_vertices,false,6},
    {"d3ddc099f279edd62828c05b10b3c4abfd3423be48d5a6ca41158240dd12e298",Pass::depth,Family::equipment_depth_slot5,true,0},
    {"5888515e857d8da168df6bdf93a2fb4a1809a642dceb2949a62dfbc07758330d",Pass::depth,Family::equipment_depth_slot5,true,0},
    {"f0687772cc8d8c7061bdb4f882af13125caae4bd06996a21cb7bd31a48751e16",Pass::depth,Family::equipment_depth_slot5,true,0},
    face_forward, stocking_forward,
};
void check(const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc, Pass expected, Family family) {
    auto actual_family = Family::leg;
    auto actual = mhwi::classify_equipment_pipeline(desc,actual_family);
    assert(actual == expected);
    if (expected != Pass::none) assert(actual_family == family);
}

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) return 2;
    const std::string_view mode=argc==3 ? argv[2] : "";
    if (!mode.empty() && mode!="--baseline" && mode!="--batch" && mode!="--accepted-a" && mode!="--slot12-pairs" && mode!="--accepted-b" && mode!="--forward" && mode!="--rootfix") return 2;
    const bool include_forward=mode=="--forward" || mode=="--rootfix";
    const bool extended=include_forward || mode=="--slot12-pairs" || mode=="--accepted-b";
    const bool batch=extended || mode=="--batch" || mode=="--accepted-a";
    // The standard VS also has its original Equal, no-write color route.
    const auto standard_bytes=read_shader(argv[1],standard_forward.hash);
    auto forward=descriptor(standard_forward,standard_bytes);
    auto family=Family::standard;
    bool strict_root=false;
    if (mhwi::classify_equipment_pipeline(forward,family,&strict_root)!=Pass::forward ||
        family!=Family::equipment_vertices || !strict_root) {
        std::cerr<<"FAIL standard forward requires verified root\n";
        return 1;
    }
    for (UINT rt=0; rt<=D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; ++rt) {
        forward.NumRenderTargets=rt;
        check(forward,rt==3 ? Pass::forward : Pass::none,Family::equipment_vertices);
    }
    forward.NumRenderTargets=3;
    for (auto format : {DXGI_FORMAT_D16_UNORM,DXGI_FORMAT_D32_FLOAT})
    for (auto enabled : {FALSE,TRUE})
    for (auto writes : {D3D12_DEPTH_WRITE_MASK_ZERO,D3D12_DEPTH_WRITE_MASK_ALL})
    for (int compare=D3D12_COMPARISON_FUNC_NEVER; compare<=D3D12_COMPARISON_FUNC_ALWAYS; ++compare) {
        forward.DSVFormat=format;
        auto& depth=forward.DepthStencilState;
        depth.DepthEnable=enabled;
        depth.DepthWriteMask=writes;
        depth.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(compare);
        const bool valid=format==DXGI_FORMAT_D32_FLOAT && enabled;
        const bool accepted_forward=valid && writes && compare==D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        const bool color=valid && !writes && compare==D3D12_COMPARISON_FUNC_EQUAL;
        check(forward,accepted_forward ? Pass::forward : color ? Pass::color : Pass::none,
              accepted_forward ? Family::equipment_vertices : Family::standard);
    }
    std::cout<<"PASS standard forward strict root, RT and depth states, legacy color preserved\n";
    for (const auto& c : legacy) {
        auto bytes = read_shader(argv[1], c.hash);
        auto desc = descriptor(c,bytes);
        for (UINT rt=0; rt<=D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; ++rt) {
            desc.NumRenderTargets=rt;
            const bool broad=c.family==Family::standard || c.family==Family::face || c.family==Family::leg;
            check(desc,(broad || rt==c.rt) ? c.pass : Pass::none,c.family);
        }
        std::cout << "legacy " << c.hash << " pass=" << int(c.pass) << " family=" << int(c.family) << '\n';
    }
    constexpr char passthrough[] = "float4 main(float4 p : POSITION) : SV_Position { return p; }";
    Microsoft::WRL::ComPtr<ID3DBlob> unknown;
    assert(SUCCEEDED(D3DCompile(passthrough,sizeof(passthrough),nullptr,nullptr,nullptr,"main","vs_5_0",
                                0,0,&unknown,nullptr)));
    unsigned tested = 0, accepted = 0;
    auto test_case=[&](const char* id,const Case& c,bool supported,bool strict) {
        auto bytes = read_shader(argv[1], c.hash);
        const auto good = descriptor(c,bytes);
        auto actual_family=Family::standard;
        bool requires_root=false;
        const auto pass=mhwi::classify_equipment_pipeline(good,actual_family,&requires_root);
        assert(pass==(supported ? c.pass : Pass::none) && requires_root==(strict && supported));
        for (auto format : {DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_D16_UNORM})
        for (auto enabled : {TRUE,FALSE})
        for (UINT rt = 0; rt <= D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT; ++rt)
        for (int compare = D3D12_COMPARISON_FUNC_NEVER; compare <= D3D12_COMPARISON_FUNC_ALWAYS; ++compare)
        for (auto mask : {D3D12_DEPTH_WRITE_MASK_ZERO,D3D12_DEPTH_WRITE_MASK_ALL}) {
            auto d = good;
            d.DSVFormat = format;
            d.DepthStencilState.DepthEnable = enabled;
            d.NumRenderTargets = rt;
            d.DepthStencilState.DepthFunc = static_cast<D3D12_COMPARISON_FUNC>(compare);
            d.DepthStencilState.DepthWriteMask = mask;
            const bool match = supported && format == good.DSVFormat && enabled && rt == c.rt &&
                compare == good.DepthStencilState.DepthFunc && mask == good.DepthStencilState.DepthWriteMask;
            check(d, match ? c.pass : Pass::none, c.family);
            ++tested;
            accepted += match;
        }
        if (strict) {
            auto invalid=good;
            invalid.DepthStencilState.DepthWriteMask=static_cast<D3D12_DEPTH_WRITE_MASK>(2);
            check(invalid,Pass::none,c.family);
            invalid=good;
            invalid.NumRenderTargets=D3D12_SIMULTANEOUS_RENDER_TARGET_COUNT+1;
            check(invalid,Pass::none,c.family);
            invalid=good;
            invalid.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;
            check(invalid,Pass::none,c.family);
        }
        auto d = good;
        d.VS = {unknown->GetBufferPointer(),unknown->GetBufferSize()};
        check(d, Pass::none, c.family);
        d = good;
        d.VS.pShaderBytecode = nullptr;
        check(d, Pass::none, c.family);
        d = good;
        d.VS.BytecodeLength = 0;
        check(d, Pass::none, c.family);
        d.VS.BytecodeLength = SIZE_T((std::numeric_limits<ULONG>::max)()) + 1;
        check(d, Pass::none, c.family);
        // A known digest in the pixel stage cannot authorize an unknown vertex shader.
        d = good;
        d.PS = d.VS;
        d.VS = {unknown->GetBufferPointer(),unknown->GetBufferSize()};
        check(d, Pass::none, c.family);
        bytes.back() ^= 1;
        check(good, Pass::none, c.family);
        std::cout << id << " " << c.hash << " legal PSO pass=" << int(supported ? c.pass : Pass::none)
                  << " family=" << (supported ? int(c.family) : -1) << '\n';
    };
    for (const auto& pair : pairs) {
        const bool rose=std::string_view(pair.id)=="S01";
        if ((!rose && !batch) || (pair.require_verified_root && !extended)) continue;
        const bool supported=pair.require_verified_root ? (mode=="--slot12-pairs" || include_forward) :
                             rose ? mode!="--baseline" : mode!="--accepted-a";
        for (const auto& c : pair.passes) test_case(pair.id,c,supported,pair.require_verified_root);
    }
    if (include_forward) test_case("S15",demon_forward,mode=="--forward",true);
    std::cout << "PASS 13 legacy routes x 9 RT counts, strict PSOs " << accepted << "/" << tested
              << ", six bytecode/stage rejections per strict VS\n";
}
