// Synthetic mesh, actual D3D12 stream output and predicate branch selection.
// Use the fixture's draw recorder and independent GPU readback verifier.
#define MHWI_CBMODEL_DRAW_TEST
#include "equipment_draws.cpp"
namespace fixture {
using Pass = mhwi::EquipmentDrawPass;
ComPtr<Queue> transfer;
ComPtr<ID3D12Resource> dest;
ComPtr<ID3D12DescriptorHeap> table_heap;
D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
D3D12_CONSTANT_BUFFER_VIEW_DESC cbv{};
unsigned char* mapped{};
constexpr UINT64 player = 0xabc000;
void init(bool hardware, bool split) {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter1> adapter;
    assert(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))));
    if (hardware) {
        SIZE_T best = 0;
        for (UINT i = 0; ; ++i) {
            ComPtr<IDXGIAdapter1> next;
            const auto hr = factory->EnumAdapters1(i, &next);
            if (hr == DXGI_ERROR_NOT_FOUND) break;
            assert(SUCCEEDED(hr));
            DXGI_ADAPTER_DESC1 info{};
            assert(SUCCEEDED(next->GetDesc1(&info)));
            if ((info.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || (adapter && info.DedicatedVideoMemory <= best) ||
                FAILED(D3D12CreateDevice(next.Get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr))) continue;
            adapter = next;
            best = info.DedicatedVideoMemory;
        }
        assert(adapter);
    } else assert(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter))));
    assert(SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))));
    DXGI_ADAPTER_DESC1 info{};
    assert(SUCCEEDED(adapter->GetDesc1(&info)));
    std::wcout << L"adapter=" << info.Description << std::endl;
    copied::split = split;
    assert(initialize_weights(device.Get()));
    D3D12_COMMAND_QUEUE_DESC q{};
    assert(SUCCEEDED(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue))));
    q.Type = D3D12_COMMAND_LIST_TYPE_COPY;
    assert(SUCCEEDED(device->CreateCommandQueue(&q, IID_PPV_ARGS(&transfer))));
    const UINT64 ring_size = split ? 1024 * 1024 : 4096;
    model_constants = buffer(ring_size, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    assert(SUCCEEDED(model_constants->Map(0, nullptr, reinterpret_cast<void**>(&mapped))));
    std::memset(mapped, 0, ring_size);
    model_constants_bytes = mapped;
    model_constants_size = ring_size;
    model_constants_base = model_constants->GetGPUVirtualAddress();
    if (split) {
        dest = buffer(ring_size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
        copied::draw_base = dest->GetGPUVirtualAddress();
        assert(copied::device_hooks(device.Get()));
    }
    assert(CreateRoot::install(device.Get(), create_root));
    assert(probe_command_lists(device.Get()));
    assert(hook_submission_queues(device.Get(), queue.Get(), true));
    assert(finish_hook_startup(true));
    use_installed_hooks = true;
    D3D12_ROOT_PARAMETER params[22]{};
    for (UINT i = 0; i<22; ++i) {
        params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[i].Constants = {10+i, 0, 1};
        params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    }
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 4, 0, 0, 0};
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[2].DescriptorTable = {1, &range};
    if (!split) {
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[2].Constants = {12, 0, 1};
        params[21].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[21].Descriptor = {3, 0};
    } else {
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        assert(SUCCEEDED(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&table_heap))));
        cpu = table_heap->GetCPUDescriptorHandleForHeapStart();
        // Only b3 points into the submitted copy. A wrong slot must fail readback.
        for (unsigned i = 0; i < 3; ++i) {
            const D3D12_CONSTANT_BUFFER_VIEW_DESC other{copied::draw_base + 256 * i, 256};
            device->CreateConstantBufferView(&other, cpu);
            cpu.ptr += copied::stride;
        }
        cbv = {copied::draw_base + 768, 256};
        hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ComPtr<ID3D12DescriptorHeap> staging;
        assert(SUCCEEDED(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&staging))));
        const auto source = staging->GetCPUDescriptorHandleForHeapStart();
        const D3D12_CPU_DESCRIPTOR_HANDLE tmp{source.ptr + copied::stride};
        device->CreateConstantBufferView(&cbv, source);
        device->CopyDescriptorsSimple(1, tmp, source, hd.Type);
        device->CopyDescriptors(1, &cpu, nullptr, 1, &tmp, nullptr, hd.Type);
    }
    D3D12_ROOT_SIGNATURE_DESC root{};
    root.NumParameters = split ? 3u : 22u;
    root.pParameters = params;
    root.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT | D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT;
    ComPtr<ID3DBlob> serialized, shader;
    assert(SUCCEEDED(D3D12SerializeRootSignature(&root, D3D_ROOT_SIGNATURE_VERSION_1, &serialized, nullptr)));
    assert(SUCCEEDED(device->CreateRootSignature(0, serialized->GetBufferPointer(), serialized->GetBufferSize(), IID_PPV_ARGS(&signature))));
    constexpr char vs[] = "float3 main(float3 p : POSITION) : POSITION { return p; }";
    assert(SUCCEEDED(D3DCompile(vs, sizeof(vs), nullptr, nullptr, nullptr,"main","vs_5_0", 0, 0, &shader, nullptr)));
    const UINT stride = 12;
    D3D12_SO_DECLARATION_ENTRY so{0,"POSITION", 0, 0, 3, 0};
    D3D12_INPUT_ELEMENT_DESC pos{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = signature.Get();
    desc.VS = {shader->GetBufferPointer(), shader->GetBufferSize()};
    desc.InputLayout = {&pos, 1};
    desc.StreamOutput = {&so, 1, &stride, 1, D3D12_SO_NO_RASTERIZED_STREAM};
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
    desc.SampleMask = UINT_MAX;
    desc.SampleDesc.Count = 1;
    assert(SUCCEEDED(device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pso))));
}
void descriptor_ranges() {
    using namespace copied;
    const Cpu src{0x10000}, dst{0x110000}, guard{0x210000};
    const auto type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    // Use a synthetic descriptor spacing and restore the device stride.
    const auto saved_stride = stride;
    stride = 32;
    view(guard.ptr) = {guard.ptr, draw_base, ++descriptor_id, 256};
    const auto saved = view(guard.ptr).version;
    for (UINT n : {8191u, 8192u, 8193u}) {
        const auto tail = UINT64(n-1)*stride;
        view(src.ptr+tail) = {src.ptr+tail, draw_base+256, ++descriptor_id, 256};
        view(dst.ptr) = {dst.ptr, draw_base, ++descriptor_id, 256};
        view(src.ptr) = {};
        view(dst.ptr+tail) = {};
        const Cpu ranges[] = {src, {src.ptr+tail}};
        const UINT sizes[] = {n-1, 1};
        propagate(1, &dst, &n, 2, ranges, sizes, type);
        assert(!lookup(dst.ptr).version && lookup(dst.ptr+tail).address == draw_base+256);
        assert(lookup(guard.ptr).version == saved);
    }
    stride = saved_stride;
    std::cout << "PASS descriptor ranges" << std::endl;
}
void upload_owner(UINT64 owner, bool sync = true, bool large = false) {
    std::memcpy(mapped+256+160, &owner, 8);
    if (!copied::split) return;
    ComPtr<ID3D12CommandAllocator> a;
    ComPtr<List> l;
    assert(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COPY, IID_PPV_ARGS(&a))));
    assert(SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COPY, a.Get(), nullptr, IID_PPV_ARGS(&l))));
    if (large) l->CopyBufferRegion(dest.Get(), 768, model_constants.Get(), 256, model_constants_size-768);
    else l->CopyBufferRegion(dest.Get(), 768, model_constants.Get(), 256, 256);
    assert(SUCCEEDED(l->Close()));
    ID3D12CommandList* batch[]{l.Get()};
    transfer->ExecuteCommandLists(1, batch);
    ComPtr<ID3D12Fence> done;
    assert(SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&done))));
    assert(SUCCEEDED(transfer->Signal(done.Get(), 1)));
    if (sync) assert(SUCCEEDED(queue->Wait(done.Get(), 1)));
    assert(SUCCEEDED(done->SetEventOnCompletion(1, nullptr)));
    const auto* snapshot = copied::latest(cbv.BufferLocation);
    assert(snapshot);
    if (large) {
        assert(snapshot->units.size() == 1 && snapshot->units.front().offset == 768);
        std::memset(mapped+256+160, 0, 8); // Reuse after copy. The draw must use the snapshot.
    }
}
Target prepare() {
    auto& m = models["body.mod3"];
    m.vb_offset = 0; m.ib_offset = 48; m.raw.resize(54);
    const float data[] = {1, 2, 3, 99, 4, 5, 6, 98, 7, 8, 9, 97};
    const UINT16 idx[] = {2, 0, 1};
    std::memcpy(m.raw.data(), data, 48);
    std::memcpy(m.raw.data()+48, idx, 6);
    Geometry g{}; g.stride = 16; g.vertices = g.indices = 3; g.vb_bytes = 48; g.ib_bytes = 6;
    const float positions[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    g.positions = sha256(reinterpret_cast<const unsigned char*>(positions), 36);
    g.topology = sha256(m.raw.data()+48, 6);
    mhwi::draw_geometry.push_back(g);
    auto& preview = installed_equipment.previews[{"body.mod3", 0}];
    preview.data.geometry = g; preview.data.slot = "body"; preview.revision = 1;
    preview.data.keys.push_back({"up", {0, 2, 0}, {}});
    SlotChange wear{};
    wear.records.push_back(0);
    wear.snapshot.player = wear.snapshot.owner = player;
    std::memcpy(wear.snapshot.path.data(),"body", 5);
    publish_wear(0, wear, prepare_wear(0, 1, wear));
    m.vb.upload(m.raw.data(), 48); m.ib.upload(m.raw.data()+48, 6);
    assert(m.vb.proof->ready() && m.ib.proof->ready());
    return {{0, 0}, g, &m, {0, 2, 0, 0, 2, 0, 0, 2, 0}, 1};
}
void exercise(const Target& t, float weight, float expected, const char* mode = "normal") {
    const auto handle = equipment_selection(0);
    assert(MHWI_SetEquipmentKey(handle, 0, 0, weight));
    float readback = -1;
    assert(MHWI_GetEquipmentKeyWeight(handle, 0, 0, &readback) && readback == weight);
    next_frame();
    const std::string test = mode;
    const bool late = test == "late" || test == "late_owner" || test == "late_unsynced";
    if (!late && test != "missing")
        upload_owner(test == "owner" ? player+8 : player, test != "unsynced", test == "large");
    Commands cmd;
    auto run = [&](Pass pass) {
        return record(cmd, t, pass, {expected}, false, false, true, [&](List* list) {
            DrawPipeline meta{pass, mhwi::ShaderFamily::equipment_vertices, true, 21};
            assert(SUCCEEDED(pso->SetPrivateData(pipeline_tag, sizeof(meta), &meta)));
            list->SetPipelineState(pso.Get());
            if (copied::split) {
                ID3D12DescriptorHeap* heaps[]{table_heap.Get()};
                list->SetDescriptorHeaps(1, heaps);
                if (test != "no_table") list->SetGraphicsRootDescriptorTable(2, table_heap->GetGPUDescriptorHandleForHeapStart());
            } else list->SetGraphicsRootConstantBufferView(21, model_constants_base+256);
        });
    };
    std::vector<Result> results;
    if (test == "forward") results.push_back(run(Pass::forward));
    else {
        results.push_back(run(Pass::depth));
        if (test != "unpaired") results.push_back(run(Pass::color));
    }
    if (test == "descriptor") device->CreateConstantBufferView(&cbv, cpu);
    if (test == "invalid_copy") {
        std::unique_lock lock(state_mutex);
        copied::capture(transfer.Get(), {256, 768, model_constants_size, true}, lock);
        assert(!copied::latest(cbv.BufferLocation));
    }
    if (test == "failed_read") {
        // Force ReadProcessMemory to fail without touching the actual upload buffer.
        auto* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS);
        assert(page);
        model_constants_bytes = static_cast<const unsigned char*>(page);
        std::unique_lock lock(state_mutex);
        copied::capture(transfer.Get(), {256, 768, 256, true}, lock);
        model_constants_bytes = mapped;
        assert(VirtualFree(page, 0, MEM_RELEASE));
        assert(!copied::latest(cbv.BufferLocation));
    }
    if (test == "overwrite" || late) upload_owner(test == "late_owner" ? player+8 : player, test != "late_unsynced");
    if (test == "stale_wear") ++catalogue.generation;
    if (test == "changed_character") ++character_generation;
    cmd.execute();
    if (test == "stale_wear") --catalogue.generation;
    if (test == "changed_character") --character_generation;
    for (auto& r : results) r.check();
    assert(device->GetDeviceRemovedReason() == S_OK);
    std::cout<<"PASS "<<mode<<" requested="<<weight<<" stream="<<expected<<std::endl;
}
}
int main(int argc, char** argv) {
    using namespace fixture;
    assert(argc == 3);
    assert(std::string(argv[1]) == "copied" || std::string(argv[1]) == "direct");
    assert(std::string(argv[2]) == "hardware" || std::string(argv[2]) == "warp");
    const bool split = std::string(argv[1]) == "copied";
    init(std::string(argv[2]) == "hardware", split);
    const auto t = prepare();
    exercise(t, 0, 0);
    assert(predicates_ready && target_queue == queue);
    exercise(t, 1, 1);
    exercise(t, .25f, .25f);
    exercise(t, .75f, .75f,"forward");
    exercise(t, 1, 0,"owner");
    exercise(t, 1, 0,"unpaired");
    exercise(t, 1, 0,"stale_wear");
    if (split) {
        exercise(t, 1, 1, "large");
        exercise(t, 1, 0, "invalid_copy");
        exercise(t, 1, 0, "failed_read");
        exercise(t, 1, 0, "changed_character");
        exercise(t, 1, 0, "no_table");
        copied::clear_history();
        exercise(t, 1, 0,"missing");
        exercise(t, 1, 0,"unsynced");
        exercise(t, 1, 0,"descriptor");
        exercise(t, 1, 0,"overwrite");
        copied::clear_history();
        exercise(t, .5f, .5f,"late");
        // Keep the previous snapshot alive across frames at exactly the same b3.
        exercise(t, .75f, .75f,"late");
        exercise(t, 1, 0,"late_owner");
        exercise(t, .25f, .25f,"late");
        exercise(t, 1, 0,"late_unsynced");
    }
    exercise(t, 0, 0);
    if (split) descriptor_ranges();
    for (auto& control : controls) control.list.Reset();
    for (auto& signal : copied::signals) signal.fence_ref.Reset();
    return 0;
}
