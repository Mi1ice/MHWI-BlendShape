// Fail the protection request at a real, previously unseen D3D12 method slot.
// Only this host substitutes the OS call. Installation, rollback and dispatch are production code.
#include <windows.h>
#include <cassert>
namespace {
void* denied_slot{};
unsigned denied_installs{};
BOOL WINAPI protect_slot(void* address, SIZE_T size, DWORD protection, DWORD* previous) {
    if (address == denied_slot && protection == PAGE_READWRITE) {
        ++denied_installs;
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return VirtualProtect(address,size,protection,previous);
}
}
#include <future>
#define MHWI_AUTHOR_TEST
#define VirtualProtect protect_slot
#define MHWI_HOOK_READINESS_TEST
#include "equipment_draws.cpp"
#undef VirtualProtect

namespace {
using namespace fixture;
using Pass = mhwi::EquipmentDrawPass;

void deny_new_method(D3D12_COMMAND_LIST_TYPE type, unsigned slot) {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> native;
    assert(device->CreateCommandAllocator(type,IID_PPV_ARGS(&allocator)) == S_OK);
    assert(CreateList::original(device.Get())(device.Get(),0,type,allocator.Get(),nullptr,
                                              IID_PPV_ARGS(&native)) == S_OK);
    auto* table = CopyBuffer::table(native.Get());
    assert(!CopyBuffer::originals.count(table));
    denied_slot = &table[slot];
    assert(native->Close() == S_OK);
}

void native_copy(D3D12_COMMAND_LIST_TYPE type) {
    D3D12_COMMAND_QUEUE_DESC desc{};
    desc.Type = type;
    ComPtr<Queue> commands;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> list;
    assert(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&commands)) == S_OK);
    assert(device->CreateCommandAllocator(type,IID_PPV_ARGS(&allocator)) == S_OK);
    assert(device->CreateCommandList(0,type,allocator.Get(),nullptr,IID_PPV_ARGS(&list)) == S_OK);
    auto readback = buffer(8,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    list->CopyBufferRegion(readback.Get(),0,predicate_values.Get(),sizeof(UINT64),sizeof(UINT64));
    assert(list->Close() == S_OK);
    ID3D12CommandList* one[]{list.Get()};
    commands->ExecuteCommandLists(1,one);
    ComPtr<ID3D12Fence> done;
    assert(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&done)) == S_OK);
    assert(commands->Signal(done.Get(),1) == S_OK && done->SetEventOnCompletion(1,nullptr) == S_OK);
    void* data{};
    assert(readback->Map(0,nullptr,&data) == S_OK && *static_cast<const UINT64*>(data) == 1);
    readback->Unmap(0,nullptr);

    ComPtr<List> original, observed;
    const auto bad_node = UINT_MAX;
    const auto hr = CreateList::original(device.Get())(device.Get(),bad_node,type,allocator.Get(),nullptr,
                                                        IID_PPV_ARGS(&original));
    assert(FAILED(hr) && device->CreateCommandList(bad_node,type,allocator.Get(),nullptr,IID_PPV_ARGS(&observed)) == hr);
    assert(!original && !observed);
}

void check_api(const Target& t, float expected) {
    MHWI_EquipmentInfo info{};
    assert(MHWI_EquipmentAt(t.id.first,&info) && MHWI_EquipmentWear(info.generation));
    unsigned keys{}, status{};
    assert(MHWI_EquipmentMesh(info.generation,t.id.second,&keys) && keys == t.key_count);
    assert(MHWI_EquipmentMeshStatus(info.generation,t.id.second,&status) && status == MHWI_DATA_LOADED);
    assert(MHWI_EquipmentKeyName(info.generation,t.id.second,0,nullptr,0) > 1);
    MHWI_EquipmentWrite set{info.generation,t.id.second,0,.25f};
    unsigned part{};
    assert(!runtime_ready.load() && !can_submit_weights);
    assert(!MHWI_SetEquipmentKey(set.handle,set.mesh,set.key,set.weight));
    assert(MHWI_SetEquipmentKeys(&set,1,&part) == MHWI_GROUP_REJECTED && part == MHWI_EQUIPMENT_SLOTS);
    assert(MHWI_ReloadEquipmentPreviewChecked(set.handle,set.mesh) == MHWI_PREVIEW_REJECTED);
    float value{};
    assert(MHWI_GetEquipmentKeyWeight(set.handle,set.mesh,set.key,&value) && value == expected);
}

Submit::Function forward_submit{};
ID3D12CommandList* counted_lists[2]{};
unsigned forwards[2]{};
void STDMETHODCALLTYPE count_forwards(Queue* q, UINT n, ID3D12CommandList* const* items) {
    for (UINT i=0; i<n; ++i)
        for (unsigned j=0; j<2; ++j)
            if (items[i] == counted_lists[j]) ++forwards[j];
    forward_submit(q,n,items);
}

bool slot_available(unsigned slot) {
    std::vector<std::shared_ptr<const unsigned>> held;
    while (auto lease = shape_slots.acquire(fence->GetCompletedValue())) {
        if (*lease == slot) return true;
        held.push_back(std::move(lease));
    }
    return false;
}

void late_failure(const Target& t) {
    Commands inflight, recorded;
    auto applied = record(inflight,t,Pass::forward,{1,0},false,false);
    auto fallback = record(recorded,t,Pass::forward,{0,0},false,false);
    const unsigned a = *lists.at(inflight.list.Get()).candidates.at(0).weight->slot;
    const unsigned b = *lists.at(recorded.list.Get()).candidates.at(0).weight->slot;
    assert(a != b && inflight.list->Close() == S_OK && recorded.list->Close() == S_OK);
    counted_lists[0] = inflight.list.Get();
    counted_lists[1] = recorded.list.Get();
    auto& original = Submit::originals.at(Submit::table(queue.Get()));
    forward_submit = original;
    original = count_forwards;
    ComPtr<ID3D12Fence> hold;
    assert(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&hold)) == S_OK);
    assert(queue->Wait(hold.Get(),1) == S_OK);
    const auto before = fence_value;
    queue->ExecuteCommandLists(1,&counted_lists[0]);
    assert(fence_value == before+1 && fence->GetCompletedValue() < fence_value);

    deny_new_method(D3D12_COMMAND_LIST_TYPE_COMPUTE,15);
    ComPtr<ID3D12CommandAllocator> alloc;
    ComPtr<List> first_compute;
    assert(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE,IID_PPV_ARGS(&alloc)) == S_OK);
    assert(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_COMPUTE,alloc.Get(),nullptr,
                                     IID_PPV_ARGS(&first_compute)) == S_OK && first_compute->Close() == S_OK);
    assert(denied_installs == 1);
    check_api(t,1);
    queue->ExecuteCommandLists(1,&counted_lists[1]);
    assert(fence_value == before+2 && forwards[0] == 1 && forwards[1] == 1);
    original = forward_submit;

    // A closed list may start a new recording with another allocator while the old
    // submission is in flight. Keep both original allocators and GPU resources alive.
    ComPtr<ID3D12CommandAllocator> fresh;
    assert(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&fresh)) == S_OK);
    for (auto* list : {inflight.list.Get(),recorded.list.Get()})
        assert(list->Reset(fresh.Get(),nullptr) == S_OK && list->Close() == S_OK);
    assert(!slot_available(a) && !slot_available(b));
    assert(hold->Signal(1) == S_OK && fence->SetEventOnCompletion(fence_value,nullptr) == S_OK);
    assert(slot_available(a) && slot_available(b));
    applied.check();
    fallback.check();
    std::cout << "late submit forwards=" << forwards[0] << "," << forwards[1]
              << " GPU weights=1,0 retirement=" << before << "->" << fence_value
              << " both slots unavailable before completion, reusable after completion\n";
    native_copy(D3D12_COMMAND_LIST_TYPE_COMPUTE);
}

// Isolated process per order. Pause at the API boundary or inside group preparation.
std::promise<void> reached, resume_write;
const char* pause_stage{};
void write_race(bool write_first, const char* root, const char* shape) {
    const auto a = load_target(root, shape, 0).id;
    const auto b = load_target(root, shape, 1).id;
    assert(finish_hook_startup(true));
    const auto handle = equipment_selection(a.first);
    assert(MHWI_SetEquipmentKey(handle, a.second, 0, .25f));
    next_frame();
    const MHWI_EquipmentWrite writes[]{{handle,a.second,0,.75f}, {handle,b.second,0,.5f}};
    pause_stage = write_first ? "group preparation" : "before weight lock";
    mhwi::author::inject = [](const char* stage) {
        if (!strcmp(stage, pause_stage)) {
            reached.set_value();
            resume_write.get_future().wait();
        }
    };
    unsigned failed = 99;
    auto writer = std::async(std::launch::async, [&] { return MHWI_SetEquipmentKeys(writes, 2, &failed); });
    assert(reached.get_future().wait_for(std::chrono::seconds(10)) == std::future_status::ready);
    if (write_first) {
        assert(!state_mutex.try_lock() && runtime_ready.load());
        resume_write.set_value();
    }
    assert(!required_hook(false, "COMPUTE", "CopyBufferRegion"));
    assert(!runtime_ready.load() && !can_submit_weights);
    if (!write_first) resume_write.set_value();
    const int result = writer.get();
    mhwi::author::inject = nullptr;
    assert(result == (write_first ? MHWI_GROUP_ACCEPTED : MHWI_GROUP_REJECTED));
    assert(failed == MHWI_EQUIPMENT_SLOTS);
    assert(!MHWI_SetEquipmentKey(handle, a.second, 0, 1));
    float x{}, y{};
    assert(MHWI_GetEquipmentKeyWeight(handle, a.second, 0, &x) && x == (write_first ? .75f : .25f));
    assert(MHWI_GetEquipmentKeyWeight(handle, b.second, 0, &y) && y == (write_first ? .5f : 0.f));
    const auto& groups = equipment_weights.groups();
    if (write_first) assert(groups.size()==2 && groups.at(a)==TargetSet({a,b}) && groups.at(b)==groups.at(a));
    else assert(groups.empty());
    assert(frame_records().at(a).weights[0]==.25f && !frame_records().at(b).requested);
    assert(equipment_weights.wears()[b.first].requests.at(1).requested == write_first);
    std::cout << "PASS weight race write_first=" << write_first << " result=" << result << " failed=" << failed
              << " requests=" << x << "," << y << " groups=" << groups.size() << " frame=" << frame << " samples=.25,0\n";
}

void run(std::string_view mode, const char* root, const char* shape) {
    use_installed_hooks = true;
    setup_device(false);
    std::vector<Target> targets{load_target(root,shape)};
    const auto& t = targets.front();
    assert(t.key_count == 2);
    const bool copy = mode == "copy", bind = mode == "bind", draw_fault = mode == "draw";
    const bool late = mode == "late", other = mode == "prerequisite";
    const bool window = mode == "publication";
    assert(copy || bind || draw_fault || late || other || window || mode == "success");
    if (other) {
        SetEnvironmentVariableW(L"MHWI_OBSERVER_LOG",nullptr); // Keep diagnostics in this host.
        assert(observe_existing_device(nullptr) == 1); // This host is not the supported game executable.
        check_api(t,0);
    }
    ComPtr<IDXGIFactory2> factory;
    ComPtr<IDXGISwapChain1> chain;
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = desc.Height = 16;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    assert(CreateDXGIFactory1(IID_PPV_ARGS(&factory)) == S_OK);
    assert(factory->CreateSwapChainForComposition(queue.Get(),&desc,nullptr,&chain) == S_OK);
    if (copy) deny_new_method(D3D12_COMMAND_LIST_TYPE_COPY,15);
    if (bind || draw_fault) deny_new_method(D3D12_COMMAND_LIST_TYPE_DIRECT,bind ? 44 : 13);
    assert(CreatePipeline::install(device.Get(),create_pipeline));
    assert(CreateCommitted::install(device.Get(),create_committed));
    assert(CreateRoot::install(device.Get(),create_root));
    const bool observed = probe_command_lists(device.Get());
    if (other) denied_slot = &Present::table(chain.Get())[8];
    const bool presentation = required_hook(Present::install(chain.Get(),present),"swapchain","Present");
    const bool queues = hook_submission_queues(device.Get(),queue.Get(),presentation);
    const bool start_fault = copy || bind || draw_fault;
    assert(observed == !start_fault && queues == !other);
    assert(denied_installs == unsigned(start_fault || other));
    if (window) {
        deny_new_method(D3D12_COMMAND_LIST_TYPE_COMPUTE,15);
        native_copy(D3D12_COMMAND_LIST_TYPE_COMPUTE);
        assert(denied_installs == 1);
    }
    const bool ready = finish_hook_startup(observed && queues);
    assert(ready == (!start_fault && !other && !window));
    native_copy(copy ? D3D12_COMMAND_LIST_TYPE_COPY : D3D12_COMMAND_LIST_TYPE_DIRECT);
    auto& model = *t.model;
    model.vb.upload(model.raw.data()+model.vb_offset,field<uint64_t>(model.raw.data()+24));
    model.ib.upload(model.raw.data()+model.ib_offset,field<uint32_t>(model.raw.data()+16)*2);
    next_frame();
    batch(targets,{{0,0}},0,1);
    if (ready) {
        assert(target_queue == queue && predicates_ready);
        write(targets,{{1,0}});
        next_frame();
        batch(targets,{{1,0}},0,1);
        if (late) late_failure(t);
        else write(targets,{{0,0}});
    }
    if (!ready || late) {
        check_api(t,late ? 1.f : 0.f);
        // A later successful install on the same table cannot re-enable writes.
        if (denied_slot && !other) {
            denied_slot = nullptr;
            native_copy((late || window) ? D3D12_COMMAND_LIST_TYPE_COMPUTE :
                        copy ? D3D12_COMMAND_LIST_TYPE_COPY : D3D12_COMMAND_LIST_TYPE_DIRECT);
            check_api(t,late ? 1.f : 0.f);
        }
    }
    next_frame();
    batch(targets,{{0,0}},0,1);
    assert(device->GetDeviceRemovedReason() == S_OK);
}
}

int main(int argc, char** argv) {
    assert(argc == 4);
    const std::string mode = argv[1];
    if (mode == "write-first" || mode == "disable-first") {
        write_race(mode == "write-first", argv[2], argv[3]);
        return 0;
    }
    const std::string path = "hook-"+mode+".log";
    observer_output = CreateFileA(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,0,nullptr);
    assert(observer_output != INVALID_HANDLE_VALUE);
    run(mode,argv[2],argv[3]);
    CloseHandle(observer_output.exchange(INVALID_HANDLE_VALUE));
    std::ifstream file(path);
    const std::string logs{std::istreambuf_iterator<char>(file),{}};
    std::string detail;
    if (mode == "copy") detail = "startup object=COPY method=CopyBufferRegion";
    if (mode == "bind") detail = "startup object=DIRECT method=IASetVertexBuffers";
    if (mode == "draw") detail = "startup object=DIRECT method=DrawIndexedInstanced";
    if (mode == "prerequisite") detail = "startup object=swapchain method=Present";
    if (mode == "publication") detail = "startup object=COMPUTE method=CopyBufferRegion";
    if (mode == "late") detail = "runtime object=COMPUTE method=CopyBufferRegion";
    const std::string prefix = "fallback reason=required_hook stage=";
    const auto pos = logs.find(prefix);
    if (detail.empty()) assert(pos == logs.npos);
    else assert(pos != logs.npos && logs.compare(pos,prefix.size()+detail.size(),prefix+detail) == 0 &&
                logs.find(prefix,pos+1) == logs.npos);
    for (auto& control : controls) control.list.Reset();
    std::cout << "PASS hook readiness mode=" << mode << " denied_installs=" << denied_installs
              << " first=" << detail << " native HRESULT/copy/GPU draws verified\n";
}
