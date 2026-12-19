// D3D12 integration test. Run against the paired equipment exports and Blender .f32 references.
// The fixture supplies the wear and CBModel owner. All IA bindings, upload fences,
// predication, draw recording, submissions and stream-output reads use D3D12.
#include "../src/equipment_runtime.cpp"
#include "load_fixture_file.h"
#include "../../examples/equipment_command.h"
#include <dxgi1_4.h>
#include <d3dcompiler.h>
#include <cassert>
#include <iostream>
#include <functional>
#include "equipment_shader_fixture.h"

namespace fixture {
using namespace mhwi::equipment;
namespace fs = std::filesystem;
ComPtr<ID3D12Device> device;
ComPtr<Queue> queue;
ComPtr<ID3D12RootSignature> signature;
ComPtr<Pipeline> pso;
std::array<unsigned char, 256 * 8> owners{};
bool use_installed_hooks = false;

ComPtr<ID3D12Resource> buffer(size_t size, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES initial) {
    ComPtr<ID3D12Resource> result;
    assert(create_buffer(device.Get(), size, heap, initial, result));
    return result;
}
struct Commands {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> list;
    Commands() {
        assert(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))));
        assert(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list))));
        if (!use_installed_hooks) reset_state(list.Get(), nullptr);
        lists[list.Get()].last_queue = queue.Get();
    }
    void execute() {
        assert(SUCCEEDED(list->Close()));
        ID3D12CommandList* batch[]{list.Get()};
        if (use_installed_hooks) queue->ExecuteCommandLists(1, batch);
        else submit(queue.Get(), 1, batch);
        ComPtr<ID3D12Fence> done;
        assert(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&done))));
        assert(SUCCEEDED(queue->Signal(done.Get(),1)) && SUCCEEDED(done->SetEventOnCompletion(1,nullptr)));
        assert(done->GetCompletedValue()==1);
    }
    ~Commands() { if (!use_installed_hooks) lists.erase(list.Get()); }
};
struct Stream {
    ComPtr<ID3D12Resource> resource;
    std::shared_ptr<mhwi::VerifiedMeshStream> proof;
    void upload(const unsigned char* bytes, size_t size) {
        if (!resource) {
            resource = buffer(size,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COMMON);
            proof = std::make_shared<mhwi::VerifiedMeshStream>();
            proof->address = resource->GetGPUVirtualAddress();
            mesh_resources[proof->address] = proof;
        }
        auto src = buffer(size,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
        void* mapped{};
        assert(SUCCEEDED(src->Map(0,nullptr,&mapped)));
        std::memcpy(mapped,bytes,size);
        src->Unmap(0,nullptr);
        Commands commands;
        if (use_installed_hooks) commands.list->CopyBufferRegion(resource.Get(),0,src.Get(),0,size);
        else copy_buffer(commands.list.Get(),resource.Get(),0,src.Get(),0,size);
        commands.execute();
    }
};
struct Model {
    std::vector<unsigned char> raw;
    size_t vb_offset{}, ib_offset{};
    Stream vb, ib;
};
struct Target {
    DrawTarget id;
    Geometry g;
    Model* model;
    std::vector<float> reference;
    size_t key_count;
};
std::map<std::string,Model> models;

void setup_device(bool hardware) {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter1> adapter;
    assert(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))));
    assert(SUCCEEDED(hardware ? factory->EnumAdapters1(0,&adapter) : factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter))));
    DXGI_ADAPTER_DESC1 info{};
    assert(SUCCEEDED(adapter->GetDesc1(&info)));
    if (hardware) assert(!(info.Flags & DXGI_ADAPTER_FLAG_SOFTWARE));
    std::wcout << L"adapter=" << info.Description << std::endl;
    assert(SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))));
    assert(initialize_weights(device.Get()));
    D3D12_COMMAND_QUEUE_DESC q{};
    assert(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))));
    if (!use_installed_hooks) {
        can_submit_weights = true;
        runtime_ready.store(true);
    }
    model_constants_bytes=owners.data();
    model_constants_base=0x10000;
    model_constants_size=owners.size();
    D3D12_ROOT_SIGNATURE_DESC root{};
    root.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT | D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT;
    ComPtr<ID3DBlob> serialized, shader;
    assert(SUCCEEDED(D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,nullptr)));
    assert(SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&signature))));
    constexpr char vs[]="float3 main(float3 p : POSITION) : POSITION { return p; }";
    assert(SUCCEEDED(D3DCompile(vs,sizeof(vs),nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&shader,nullptr)));
    const UINT stride=12;
    D3D12_SO_DECLARATION_ENTRY so{0,"POSITION",0,0,3,0};
    D3D12_INPUT_ELEMENT_DESC pos{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature=signature.Get();
    desc.VS={shader->GetBufferPointer(),shader->GetBufferSize()};
    desc.InputLayout={&pos,1};
    desc.StreamOutput={&so,1,&stride,1,D3D12_SO_NO_RASTERIZED_STREAM};
    desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
    desc.SampleMask=UINT_MAX;
    desc.SampleDesc.Count=1;
    assert(SUCCEEDED(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pso))));
}
Target load_target(const fs::path& root, fs::path shape, unsigned requested = UINT_MAX) {
    // Extended GPU cases identify a block by its independent per-ordinal reference.
    if (shape.extension() == ".f32") {
        const auto stem = shape.stem().string();
        const auto marker = stem.rfind("-lod0-");
        assert(marker != std::string::npos);
        requested = static_cast<unsigned>(std::stoul(stem.substr(marker+6)));
        shape = shape.parent_path() / (stem.substr(0,marker)+".mhwishape");
    }
    if (requested == UINT_MAX) {
        auto input = open_shape(shape);
        auto index = read_directory_index(input);
        assert(index.blocks.size() == 1);
        requested = index.blocks.front().ordinal;
    }
    installed_equipment.native=root;
    assert(load_fixture_file(shape,requested));
    const auto entry=std::find_if(installed_equipment.previews.begin(),installed_equipment.previews.end(),
        [&](const auto& item){ return item.second.file == shape && item.first.second == requested; });
    assert(entry != installed_equipment.previews.end());
    const auto& [path,ordinal]=entry->first;
    const auto& preview=entry->second;
    const auto& slot=preview.data.slot;
    const auto part=static_cast<unsigned>(std::find(std::begin(part_names),std::end(part_names),slot)-std::begin(part_names));
    assert(part < MHWI_EQUIPMENT_SLOTS);
    auto& model=models[path];
    const auto& current=equipment_catalogue(part);
    SlotChange wear{current.snapshot,current.records};
    if (model.raw.empty()) {
        model.raw=read_model(root,path);
        model.vb_offset=field<uint64_t>(model.raw.data()+80);
        model.ib_offset=field<uint64_t>(model.raw.data()+88);
        const auto table=field<uint64_t>(model.raw.data()+72);
        for (unsigned i=0; i<field<uint16_t>(model.raw.data()+8); ++i)
            if (field<uint16_t>(model.raw.data()+table+80*i+8)&1) wear.records.push_back(i);
        wear.snapshot.player=0xabc000;
        wear.snapshot.owner=wear.snapshot.player + 0x100*part;
        std::memcpy(owners.data()+256*part+160,&wear.snapshot.owner,sizeof(wear.snapshot.owner));
        assert(path.size()<wear.snapshot.path.size());
        std::memcpy(wear.snapshot.path.data(),path.c_str(),path.size()+1);
    }
    revoke_wear(part);
    publish_wear(part,wear,prepare_wear(part,current.generation+1,wear));
    const auto& g=preview.data.geometry;
    shape.replace_extension();
    shape += "-lod0-" + std::to_string(ordinal) + ".f32";
    std::ifstream ref(shape,std::ios::binary);
    std::vector<float> deltas(size_t(g.vertices)*3*preview.data.keys.size());
    assert(ref.read(reinterpret_cast<char*>(deltas.data()),deltas.size()*4));
    return {{part,ordinal},g,&model,std::move(deltas),preview.data.keys.size()};
}
struct Result {
    const Target* target;
    std::vector<float> expected;
    ComPtr<ID3D12Resource> stream,readback;
    size_t attribute_offset;
    bool copied_view;
    void check(const unsigned char* exact=nullptr, bool log_digests=false) const {
        const auto& g=target->g;
        const auto& m=*target->model;
        const auto* src=m.raw.data()+m.vb_offset+g.vertex_data_offset_bytes;
        void* mapped{};
        assert(SUCCEEDED(readback->Map(0,nullptr,&mapped)));
        const auto* bytes=static_cast<const unsigned char*>(mapped);
        assert(field<uint64_t>(bytes)==UINT64(g.indices)*12);
        auto position=[&](unsigned v,unsigned axis) {
            double result=field<float>(src+size_t(v)*g.stride+4*axis);
            for (size_t k=0; k<expected.size(); ++k)
                result+=double(expected[k])*target->reference[(k*g.vertices+v)*3+axis];
            return result;
        };
        for (unsigned j=0;j<g.indices;++j) {
            const unsigned v=field<uint16_t>(m.raw.data()+m.ib_offset+2*(g.first_index+j))-g.index_base;
            if (exact) assert(!std::memcmp(bytes+8+12*j,exact+size_t(v)*g.stride,12));
            for(unsigned a=0;a<3;++a) assert(std::abs(field<float>(bytes+8+12*j+4*a)-position(v,a))<0.00002);
        }
        if (copied_view) for (unsigned v=0; v<g.vertices; ++v) {
            const auto* actual=bytes+attribute_offset+size_t(v)*g.stride;
            const auto* original=src+size_t(v)*g.stride;
            if (exact) assert(!std::memcmp(actual,exact+size_t(v)*g.stride,g.stride));
            assert(!std::memcmp(actual+12,original+12,g.stride-12));
            for(unsigned a=0;a<3;++a) assert(std::abs(field<float>(actual+4*a)-position(v,a))<0.00002);
            if (std::all_of(expected.begin(),expected.end(),[](float w){return !w;}))
                assert(!std::memcmp(actual,original,g.stride));
        }
        if (log_digests) {
            assert(copied_view);
            std::cout << " record=" << mhwi::equipment::sha256(bytes+attribute_offset,size_t(g.vertices)*g.stride)
                      << " indexed=" << mhwi::equipment::sha256(bytes+8,size_t(g.indices)*12) << '\n';
        }
        readback->Unmap(0,nullptr);
    }
};
Result record(Commands& commands,const Target& t,mhwi::EquipmentDrawPass pass,std::vector<float> expected,
              bool other=false, bool inspect_view=true, bool known_layout=true,
              const std::function<void(List*)>& bind_shader={}) {
    const auto& g=t.g;
    const auto& m=*t.model;
    auto* list=commands.list.Get();
    const size_t output_size=8+size_t(g.indices)*12;
    Result result{&t,std::move(expected),buffer(output_size,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST),
        buffer(output_size+size_t(g.vertices)*g.stride,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST),output_size,false};
    list->CopyBufferRegion(result.stream.Get(),0,predicate_values.Get(),0,8);
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Transition={result.stream.Get(),0,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_STREAM_OUT};
    list->ResourceBarrier(1,&barrier);
    D3D12_STREAM_OUTPUT_BUFFER_VIEW out{result.stream->GetGPUVirtualAddress()+8,output_size-8,result.stream->GetGPUVirtualAddress()};
    list->SOSetTargets(0,1,&out);
    list->SetGraphicsRootSignature(signature.Get());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
    const bool depth5=pass==mhwi::EquipmentDrawPass::depth;
    DrawPipeline meta{pass,depth5 ? mhwi::ShaderFamily::equipment_depth_slot5 :
                                   mhwi::ShaderFamily::equipment_vertices,known_layout,depth5 ? 5u : 21u};
    if (!bind_shader) {
        assert(SUCCEEDED(pso->SetPrivateData(pipeline_tag,sizeof(meta),&meta)));
        if (use_installed_hooks) list->SetPipelineState(pso.Get());
        else set_pipeline(list,pso.Get());
    }
    const auto offset=g.vertex_data_offset_bytes-UINT64(g.index_base)*g.stride;
    D3D12_VERTEX_BUFFER_VIEW vb{m.vb.proof->address+offset,static_cast<UINT>(g.vb_bytes-offset),g.stride};
    D3D12_INDEX_BUFFER_VIEW ib{m.ib.proof->address,static_cast<UINT>(g.ib_bytes),DXGI_FORMAT_R16_UINT};
    if (use_installed_hooks) {
        list->IASetVertexBuffers(0,1,&vb);
        list->IASetIndexBuffer(&ib);
    } else {
        set_vertices(list,0,1,&vb);
        set_index(list,&ib);
    }
    auto& state=lists[list];
    // The captured wrist uses depth slot 5. Color can arrive with a fresh
    // direct CBV write after indirect commands discarded the binding history.
    state.dsv=pass==mhwi::EquipmentDrawPass::forward ? 0 : 1;
    if (bind_shader) {
        bind_shader(list);
    } else {
        state.model_parameter=pass==mhwi::EquipmentDrawPass::color ? std::nullopt : std::optional<UINT>{meta.model_parameter};
        state.parameter21=model_constants_base+256*(other ? 7 : t.id.first);
        state.parameter5=state.parameter21;
    }
    const auto before=state.candidates.size();
    if (use_installed_hooks) list->DrawIndexedInstanced(g.indices,1,g.first_index,0,0);
    else draw(list,g.indices,1,g.first_index,0,0);
    barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_STREAM_OUT;
    barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;
    list->ResourceBarrier(1,&barrier);
    list->CopyBufferRegion(result.readback.Get(),0,result.stream.Get(),0,output_size);
    if (inspect_view && state.candidates.size()>before && state.candidates.back().weight) {
        const auto slot=*state.candidates.back().weight->slot;
        list->CopyBufferRegion(result.readback.Get(),output_size,equipment_vertices[slot].buffer.Get(),
                               UINT64(g.index_base)*g.stride,UINT64(g.vertices)*g.stride);
        result.copied_view=true;
    } else if (inspect_view && bind_shader) {
        list->CopyBufferRegion(result.readback.Get(),output_size,m.vb.resource.Get(),g.vertex_data_offset_bytes,
                               UINT64(g.vertices)*g.stride);
        result.copied_view=true;
    }
    return result;
}
Preview& fixture_resource(DrawTarget target) {
    auto* preview = installed_equipment.find(equipment_catalogue(target.first), target.second, target.first);
    assert(preview);
    return *preview;
}
const FrameRecords& frame_records() {
    const auto* samples = equipment_weights.samples(frame);
    assert(samples);
    return *samples;
}
void next_frame() { advance_frame(); }
void write(const std::vector<Target>& targets,const std::vector<std::vector<float>>& values) {
    std::vector<MHWI_EquipmentWrite> writes;
    for(size_t i=0;i<values.size();++i)
        for(unsigned k=0;k<values[i].size();++k)
            writes.push_back({equipment_selection(targets[i].id.first),targets[i].id.second,k,values[i][k]});
    assert(MHWI_SetEquipmentKeys(writes.data(),static_cast<unsigned>(writes.size()),nullptr)==MHWI_GROUP_ACCEPTED);
}
void batch(const std::vector<Target>& targets,const std::vector<std::vector<float>>& expected,size_t begin,size_t end) {
    Commands commands;
    std::vector<Result> results;
    for(size_t i=begin;i<end;++i) {
        if (i < 2) {
            results.push_back(record(commands,targets[i],mhwi::EquipmentDrawPass::depth,expected[i]));
            results.push_back(record(commands,targets[i],mhwi::EquipmentDrawPass::color,expected[i]));
        } else results.push_back(record(commands,targets[i],mhwi::EquipmentDrawPass::forward,expected[i]));
    }
    commands.execute();
    for(const auto& result:results) result.check();
}
}

#include "equipment_shader_draws.inc"
#include "equipment_forward_draws.inc"

#if !defined(MHWI_DRAW_ALLOCATION_TEST) && !defined(MHWI_HOOK_READINESS_TEST) && !defined(MHWI_CBMODEL_DRAW_TEST)
int main(int argc,char** argv) {
    using namespace fixture;
    if (argc==6 && std::string_view(argv[1])=="--forward-draws") {
        setup_device(false);
        forward_draws(argv[2],argv[3],argv[4],argv[5]);
        return 0;
    }
    if (argc==8 && (std::string_view(argv[1])=="--cold-root-native" || std::string_view(argv[1])=="--cold-root-recovered")) {
        setup_device(false);
        shader_draws(argv[2],argv[3],argv[4],argv[5],std::stoul(argv[6]),argv[7],
                     std::string_view(argv[1])=="--cold-root-recovered");
        return 0;
    }
    if ((argc >= 5 && argc <= 7) && std::string_view(argv[1]) == "--shader-draws") {
        setup_device(false);
        shader_draws(argv[2], argv[3], argv[4], argc>=6 ? argv[5] : "S01",
                     argc==7 ? std::optional<unsigned>{std::stoul(argv[6])} : std::nullopt);
        return 0;
    }
    assert(argc==3 || argc==4);
    const bool body_regression = std::string_view(argv[1]) == "--body";
    const bool reload_regression = std::string_view(argv[1]) == "--reload";
    if (body_regression || reload_regression) assert(argc == 4);
    setup_device(std::string_view(argv[argc-1]) == "--hardware");
    if (body_regression || reload_regression) {
        std::vector<Target> targets{load_target(argv[2], argv[3], reload_regression ? 1 : 0)};
        auto& target = targets.front();
        assert(target.key_count == 2);
        auto& model = *target.model;
        model.vb.upload(model.raw.data()+model.vb_offset, field<uint64_t>(model.raw.data()+24));
        model.ib.upload(model.raw.data()+model.ib_offset, field<uint32_t>(model.raw.data()+16)*2);
        next_frame();
        batch(targets, {{0.f,0.f}}, 0, 1);
        assert(target_queue == queue && predicates_ready);
        if (reload_regression) {
            assert(target.id == DrawTarget(MHWI_ARMS, 1));
            write(targets, {{.75f,.25f}});
            next_frame();
            batch(targets, {{.75f,.25f}}, 0, 1);
            const fs::path shape = argv[3];
            fs::copy_file(shape.parent_path() / "reordered.fixture", shape, fs::copy_options::overwrite_existing);
            MHWI_EquipmentInfo arm{};
            assert(MHWI_EquipmentAt(MHWI_ARMS, &arm));
            assert(MHWI_ReloadEquipmentPreviewChecked(arm.generation, 1) == MHWI_PREVIEW_LOADED);
            target.reference = {0,0,0, -.5f,0,3, 0,0,0,  9,0,0, 9,0,0, 9,0,0,  0,4,0, 0,4,0, 0,4,0};
            next_frame();
            batch(targets, {{.25f,0,.75f}}, 0, 1);
            const EquipmentCommandApi api{MHWI_SetEquipmentKey, MHWI_SetEquipmentKeys, MHWI_GetEquipmentKeyWeight,
                MHWI_ReloadEquipmentPreviewChecked, MHWI_EquipmentMesh, MHWI_EquipmentKeyName, MHWI_EquipmentWear};
            assert(MHWI_EquipmentAt(MHWI_ARMS, &arm));
            assert(write_named_key(api, arm.generation, 1, "抬起", .5f) == NamedWriteResult::accepted);
            fs::copy_file(shape.parent_path() / "mismatch.fixture", shape, fs::copy_options::overwrite_existing);
            assert(api.reload(arm.generation, 1) == MHWI_PREVIEW_RETAINED_BASE_MISMATCH);
            next_frame();
            batch(targets, {{.25f,0,.5f}}, 0, 1);
            std::cout << "PASS V4 reload: depth/color stream output, lift delta.y .125 -> 4, "
                         "retained .75 and reselected .5 after mismatch\n";
            return 0;
        }
        assert(target.id == DrawTarget(MHWI_BODY, 0));
        for (const std::vector<float> values : {std::vector<float>{.25f,.75f}, {0.f,.75f}, {.25f,0.f}, {0.f,0.f}}) {
            write(targets, {values});
            next_frame();
            for (unsigned k = 0; k < values.size(); ++k) {
                float actual{};
                assert(MHWI_GetEquipmentKeyWeight(equipment_selection(MHWI_BODY),0,k,&actual) && actual == values[k]);
            }
            batch(targets, {values}, 0, 1);
        }
        std::cout << "PASS generic body: " << target.g.vertices
                  << " vertices, dual weights and independent zero, depth/color stream output\n";
        return 0;
    }
    const fs::path original=argv[1], ten=argv[2];
    std::vector<Target> targets;
    for (unsigned ordinal : {1u,0u}) targets.push_back(load_target(original,original/"pl/m_equip/pl001_0000/arm/mod/m_arm001_0000.mhwishape",ordinal));
    for (auto name:{"arm","helm","body","wst","leg"}) targets.push_back(load_target(ten,ten/"pl/m_equip/pl001_0000"/name/"mod"/("m_"+std::string(name)+"001_0000.mhwishape")));
    for (auto& [path,m]:models) {
        m.vb.upload(m.raw.data()+m.vb_offset,field<uint64_t>(m.raw.data()+24));
        m.ib.upload(m.raw.data()+m.ib_offset,UINT64(field<uint32_t>(m.raw.data()+16))*2);
    }
    std::vector<std::vector<float>> zero;
    for (const auto& t:targets) zero.emplace_back(t.key_count,0.f);
    auto fixed=zero;
    fixed[0]={.6f,.7f,.8f};
    fixed[1]={.25f};
    next_frame();
    assert(!target_queue && !predicates_ready);
    batch(targets,zero,0,2);
    assert(target_queue == queue && predicates_ready);
    std::cout << "PASS graphics queue discovered from V4 records before the first weight write\n";
    write(targets,{fixed[0],fixed[1]});
    next_frame();
    assert(predicates_ready);
    batch(targets,zero,0,2); // zero-weight draws provide verified prerequisites
    next_frame();
    batch(targets,fixed,0,2);
    for (size_t i=0;i<2;++i) {
        const auto& g=targets[i].g;
        std::cout<<"arm lod0="<<targets[i].id.second<<" record="<<g.record<<" first_byte="<<g.vertex_data_offset_bytes
                 <<" stride="<<g.stride<<" vertices="<<g.vertices<<" first_index="<<g.first_index
                 <<" indices="<<g.indices<<" index_base="<<g.index_base<<'\n';
    }
    std::cout<<"PASS records 6 and 0: depth/color indexed stream output, all vertices and non-position attributes\n";
    auto single=fixed;
    single[0][1]=0;
    assert(MHWI_SetEquipmentKey(equipment_selection(MHWI_ARMS),1,1,0));
    next_frame();
    batch(targets,single,0,2);
    {
        Commands commands;
        auto foreign=record(commands,targets[0],mhwi::EquipmentDrawPass::forward,zero[0],true,false);
        Target neighbor{{MHWI_ARMS,2},geometry_at(targets[0].model->raw,2),targets[0].model,{},0};
        auto unchanged=record(commands,neighbor,mhwi::EquipmentDrawPass::forward,{});
        commands.execute();
        foreign.check();
        unchanged.check();
    }
    std::cout<<"PASS single key zero, same-arm foreign owner, unselected neighboring LOD0 record\n";
    auto& arm=*targets[0].model;
    {
        const auto& g=targets[0].g;
        const auto* indices=arm.raw.data()+arm.ib_offset;
        std::vector<unsigned char> reordered(indices,indices+g.ib_bytes);
        const auto begin=size_t(g.first_index)*2;
        std::swap_ranges(reordered.begin()+begin,reordered.begin()+begin+2,reordered.begin()+begin+2);
        arm.ib.upload(reordered.data(),reordered.size());
        const auto id=fixture_resource(targets[0].id).record_draw;
        assert(!arm.ib.proof->record_indices.count(id));
        assert(arm.ib.proof->record_indices.count(fixture_resource(targets[1].id).record_draw));
        {
            Commands commands;
            auto native=record(commands,targets[0],mhwi::EquipmentDrawPass::forward,zero[0]);
            assert(!native.copied_view);
            commands.execute();
            auto* at=arm.raw.data()+arm.ib_offset+begin;
            std::swap_ranges(at,at+2,at+2); // This draw consumed the reordered IB.
            native.check();
            std::swap_ranges(at,at+2,at+2);
        }
        assert(!mhwi::record_view(g,{arm.vb.proof->address,static_cast<UINT>(g.vb_bytes),40},
            {arm.ib.proof->address,static_cast<UINT>(g.ib_bytes),DXGI_FORMAT_R16_UINT},g.indices,g.first_index,0));
        arm.ib.upload(indices,reordered.size());
    }
    {
        Commands commands;
        auto stale=record(commands,targets[0],mhwi::EquipmentDrawPass::forward,zero[0],false,false);
        const auto g=targets[0].g;
        auto modified=std::vector<unsigned char>(arm.raw.begin()+arm.vb_offset,arm.raw.begin()+arm.vb_offset+g.vb_bytes);
        modified[g.vertex_data_offset_bytes]^=1;
        auto binding=lists[commands.list.Get()].candidates.back().mesh[0];
        arm.vb.upload(modified.data(),modified.size());
        assert(!binding.current() && arm.vb.proof->record_vertices.count(fixture_resource(targets[0].id).record_draw)==0);
        arm.vb.upload(arm.raw.data()+arm.vb_offset,modified.size());
        assert(!binding.current());
        commands.execute();
        stale.check();
    }
    std::cout<<"PASS equal-count changed geometry rejected, recorded view rejected after two uploads\n";
    {
        Commands commands;
        auto& t=targets[0];
        auto applied=record(commands,t,mhwi::EquipmentDrawPass::forward,single[0]);
        assert(applied.copied_view);
        // Repeat the draw directly without touching VB, IB or predication. Only redirect stream output.
        auto* list=commands.list.Get();
        const auto bytes=applied.attribute_offset;
        Result follow{&t,zero[0],buffer(bytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST),
                      buffer(bytes,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST),bytes,false};
        list->CopyBufferRegion(follow.stream.Get(),0,predicate_values.Get(),0,8);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Transition={follow.stream.Get(),0,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_STREAM_OUT};
        list->ResourceBarrier(1,&barrier);
        const auto address=follow.stream->GetGPUVirtualAddress();
        const D3D12_STREAM_OUTPUT_BUFFER_VIEW out{address+8,bytes-8,address};
        list->SOSetTargets(0,1,&out);
        list->DrawIndexedInstanced(t.g.indices,1,t.g.first_index,0,0);
        barrier.Transition={follow.stream.Get(),0,D3D12_RESOURCE_STATE_STREAM_OUT,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1,&barrier);
        list->CopyBufferRegion(follow.readback.Get(),0,follow.stream.Get(),0,bytes);
        commands.execute();
        applied.check();
        follow.check(arm.raw.data()+arm.vb_offset+t.g.vertex_data_offset_bytes);
        std::cout<<"PASS instrumented draw followed by byte-exact native draw without rebinding\n";
    }
    {
        Commands commands;
        auto stale=record(commands,targets[0],mhwi::EquipmentDrawPass::forward,zero[0],false,false);
        const auto& candidate=lists.at(commands.list.Get()).candidates.back();
        assert(candidate.weight && candidate.mesh[0].current() && candidate.mesh[1].current());
        arm.ib.upload(arm.raw.data()+arm.ib_offset,targets[0].g.ib_bytes);
        assert(candidate.mesh[0].current() && !candidate.mesh[1].current());
        commands.execute();
        stale.check();
        batch(targets,single,0,2);
        std::cout<<"PASS identical IB reupload rejects old recording, fresh pair restored\n";
    }
    for(size_t i=2;i<targets.size();++i) fixed[i][0]=float(i+1)*.1f;
    write(targets,fixed);
    next_frame();
    batch(targets,single,0,3);
    batch(targets,single,3,7);
    next_frame();
    batch(targets,fixed,0,3);
    write(targets,zero);
    batch(targets,fixed,3,7);
    next_frame();
    batch(targets,zero,0,7);
    std::cout<<"PASS seven active records, split submissions, intervening group write, seven-target batch and byte-exact zero\n";
    write(targets,fixed);
    next_frame();
    {
        Commands commands;
        auto unsupported=record(commands,targets[0],mhwi::EquipmentDrawPass::forward,zero[0],false,false,false);
        assert(!lists[commands.list.Get()].candidates.back().weight);
        commands.execute();
        unsupported.check();
    }
    {
        mhwi::MeshBinding old{arm.vb.proof,arm.vb.proof->generation};
        assert(old.current());
        arm.vb={};
        assert(!old.current());
        const auto size=field<uint64_t>(arm.raw.data()+24);
        arm.vb.upload(arm.raw.data()+arm.vb_offset,size);
        assert(!old.current() && arm.vb.proof->ready());
        batch(targets,fixed,0,2);
    }
    {
        Commands commands;
        auto stale=record(commands,targets[0],mhwi::EquipmentDrawPass::forward,zero[0],false,false);
        auto body=record(commands,targets[4],mhwi::EquipmentDrawPass::forward,fixed[4]);
        auto& wear=attachments[MHWI_ARMS-1];
        SlotChange next{wear.snapshot,wear.records};
        revoke_wear(MHWI_ARMS);
        publish_wear(MHWI_ARMS,next,prepare_wear(MHWI_ARMS,wear.generation+1,next));
        commands.execute();
        stale.check();
        body.check();
        next_frame();
        assert(!frame_records().at(targets[0].id).requested && frame_records().at(targets[0].id).weights==zero[0]);
        assert(frame_records().at(targets[4].id).weights==fixed[4]);
    }
    std::cout<<"PASS unknown layout native draw, resource destruction/rebuild, stale recorded wear and unchanged body\n";
    {
        // Give the unrequested arm the same draw range as the requested body.
        auto& other=fixture_resource(targets[0].id);
        const auto& body=targets[4];
        const auto physical=other.data.geometry.record;
        other.data.geometry=body.g;
        other.data.geometry.record=physical;
        next_frame();
        assert(!frame_records().at(targets[0].id).requested && frame_records().at(body.id).requested);
        auto check_body=[&](bool unique) {
            Commands commands;
            auto result=record(commands,body,mhwi::EquipmentDrawPass::forward,unique ? fixed[4] : zero[4]);
            assert(lists.at(commands.list.Get()).candidates.size()==size_t(unique));
            assert(result.copied_view==unique);
            commands.execute();
            result.check();
        };
        check_body(true); // Same range alone cannot prove the arm's uploads.
        other.record_draw=fixture_resource(body.id).record_draw;
        check_body(false);
        ++other.revision;
        check_body(true); // The second sample is now stale.
        std::cout<<"PASS unrequested draw match rejects ambiguity, missing upload or stale revision restores uniqueness\n";
    }
}
#endif
