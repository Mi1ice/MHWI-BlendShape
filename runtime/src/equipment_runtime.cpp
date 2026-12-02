// D3D12 equipment runtime. The loader keeps it resident until process exit.
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <d3d12.h>
#include <dxgi.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <vector>

#include "equipment_draw_pipeline.h"
#include "vertex_cbv_bindings.h"
#include "shape_slots.h"
#include "draw_predicates.h"
#include "mesh_upload.h"
#include "equipped_slot.h"
#define MHWI_BLEND_SHAPE_EXPORTS
#include <string_view>
#include "../include/equipment_api.h"
#include "equipment_preview.h"
#ifdef MHWI_RENDER_CANDIDATE
#include <intrin.h>
#include <safetyhook.hpp>
#include "candidate/reservation_diagnostics.hpp"
#if __has_include(<renderdoc_app.h>)
#define MHWI_CAPTURE_API
#include <renderdoc_app.h>
#endif
#include "candidate/work_bridge.hpp"
#include "candidate/stock_indices.hpp"
#endif

namespace {
std::atomic<bool> runtime_ready{false};

HMODULE plugin = nullptr;
std::atomic<HANDLE> output{INVALID_HANDLE_VALUE};
std::mutex hooks_mutex;
std::mutex state_mutex;
std::mutex submission_mutex;
bool saw_draw = false;

template<class... Args>
void log(const char* format, Args... args) {
    const auto file = output.load();
    if (file == INVALID_HANDLE_VALUE) return;
    char line[512];
    const int length = sprintf_s(line, format, args...);
    if (length > 0) {
        DWORD written = 0;
        WriteFile(file, line, static_cast<DWORD>(length), &written, nullptr);
    }
}

#ifdef MHWI_RENDER_CANDIDATE
#include "candidate/startup_diagnostics.inc"
#else
namespace startup {
bool check(const char*,bool ok){return ok;}
bool hr(const char*,HRESULT value){return SUCCEEDED(value);}
bool skipped(const char*){return false;}
}
#endif

bool replace(void** slot, void* next) {
    DWORD protection;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection)) {
#ifdef MHWI_RENDER_CANDIDATE
        const auto error=GetLastError();
        startup::diagnostic("candidate hook VirtualProtect slot=%p win32=%lu\n",static_cast<void*>(slot),error);
#endif
        return false;
    }
    InterlockedExchangePointer(slot, next);
    VirtualProtect(slot, sizeof(*slot), protection, &protection);
    return true;
}

template<unsigned Index, class Result, class Object, class... Args>
struct Method {
    using Function = Result (STDMETHODCALLTYPE*)(Object*, Args...);
    inline static std::unordered_map<void**, Function> originals;

    static void** table(Object* object) { return *reinterpret_cast<void***>(object); }

    static bool install(Object* object, Function hook) {
        std::lock_guard lock(hooks_mutex);
        auto* slots = table(object);
        auto entry = originals.try_emplace(slots, reinterpret_cast<Function>(slots[Index]));
        if (!entry.second) return true;
        if (replace(&slots[Index], reinterpret_cast<void*>(hook))) return true;
        originals.erase(entry.first);
        return false;
    }

    static Function original(Object* object) {
        std::lock_guard lock(hooks_mutex);
        auto* slots = table(object);
        const auto entry = originals.find(slots);
        return entry == originals.end() ? reinterpret_cast<Function>(slots[Index]) : entry->second;
    }
};

using List = ID3D12GraphicsCommandList;
using Pipeline = ID3D12PipelineState;
using Root = ID3D12RootSignature;
using Queue = ID3D12CommandQueue;
using Microsoft::WRL::ComPtr;
constexpr GUID pipeline_tag{0x5089dc27, 0xdd02, 0x463a, {0x8d, 0xb4, 0xb4, 0x5c, 0x5d, 0xda, 0x59, 0x99}};
struct DrawPipeline {
    mhwi::EquipmentDrawPass pass;
    mhwi::ShaderFamily family;
    bool record_layout{};
    UINT model_parameter{UINT_MAX};
};
constexpr GUID root_tag{0xc80bd5fd, 0x66a7, 0x484b, {0xa3, 0x25, 0xa7, 0x96, 0x5b, 0x03, 0x35, 0x2b}};
constexpr GUID model_root_tag{0x70e90678, 0x0e37, 0x43d1, {0xb9,0x49,0xae,0x26,0x1b,0x54,0x98,0xea}};
constexpr GUID committed_mesh_tag{0x34e7ce95, 0x5780, 0x4f89, {0xac, 0xec, 0xbd, 0x4d, 0x64, 0x29, 0xa7, 0x86}};
// Build 15539686 keeps the mapped CBModel allocation alive across frames.
ComPtr<ID3D12Resource> model_constants;
D3D12_GPU_VIRTUAL_ADDRESS model_constants_base{};
UINT64 model_constants_size{};
const unsigned char* model_constants_bytes{};
template<class T> bool read_value(std::uintptr_t address, T& value);

bool draw_belongs_to(D3D12_GPU_VIRTUAL_ADDRESS b3, std::uintptr_t owner) {
    constexpr size_t unit_offset = 160; // CBModel.iUnitAddress (uint2)
    if (!owner || !model_constants_bytes || b3 < model_constants_base ||
        b3 % D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT) return false;
    const auto offset = b3 - model_constants_base;
    if (offset > model_constants_size - unit_offset - sizeof(owner)) return false;
    std::uintptr_t unit{};
    std::memcpy(&unit, model_constants_bytes + offset + unit_offset, sizeof(unit));
    return unit == owner;
}

template<class T>
std::optional<T> metadata(ID3D12Object* object, const GUID& tag) {
    T value{};
    UINT size = sizeof(value);
    if (object && SUCCEEDED(object->GetPrivateData(tag, &size, &value)) && size == sizeof(value))
        return value;
    return std::nullopt;
}

using PairKey = std::tuple<SIZE_T, D3D12_GPU_VIRTUAL_ADDRESS, D3D12_GPU_VIRTUAL_ADDRESS, UINT, DXGI_FORMAT>;

unsigned long long frame = 0;

struct WeightPair {
    std::shared_ptr<const unsigned> slot;
    mhwi::EquipmentDrawPass first_pass;
    uint64_t generation{};
    unsigned part{};
    std::pair<unsigned, unsigned> target{};
    uint64_t revision{};
    size_t vertex_prefix{};
    std::vector<float> record_weights{};
    uint64_t sampled_frame{};
    mhwi::MeshBinding vertex_source{};
    float sampled_weight(size_t key) const {
        return key < record_weights.size() ? record_weights[key] : 0.f;
    }
};

struct Candidate {
    mhwi::EquipmentDrawPass pass;
    PairKey key;
    mhwi::B1Binding b1;
    std::shared_ptr<WeightPair> weight;
    UINT64 recording;
    bool applied = false;
    std::array<mhwi::MeshBinding, 2> mesh;
};

constexpr unsigned weight_slots = 128;
constexpr unsigned control_slots = 16;
mhwi::ShapeSlots shape_slots(weight_slots);
ComPtr<ID3D12Resource> predicates;
ComPtr<ID3D12Resource> predicate_values;
ComPtr<ID3D12Fence> fence;
UINT64 fence_value = 0;
Root* startup_root = nullptr;
bool can_submit_weights = false;
bool predicates_ready = false;
ComPtr<Queue> target_queue;
ComPtr<Queue> last_signaling_queue;
std::map<PairKey, std::weak_ptr<WeightPair>> pending;

struct Control {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> list;
    UINT64 last_submission = 0;
};
std::array<Control, control_slots> controls;

bool create_buffer(ID3D12Device* device, SIZE_T bytes, D3D12_HEAP_TYPE type,
                   D3D12_RESOURCE_STATES state, ComPtr<ID3D12Resource>& resource) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = type;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = bytes;
    desc.Height = 1;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                       state, nullptr, IID_PPV_ARGS(&resource)));
}

#include "equipment_vertices.inc"

bool initialize_weights(ID3D12Device* device) {
    if (!create_buffer(device, 2 * sizeof(UINT64) * weight_slots, D3D12_HEAP_TYPE_DEFAULT,
                       D3D12_RESOURCE_STATE_COMMON, predicates) ||
        !create_buffer(device, 2 * sizeof(UINT64), D3D12_HEAP_TYPE_UPLOAD,
                       D3D12_RESOURCE_STATE_GENERIC_READ, predicate_values) ||
        FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return false;

    predicates->SetName(L"MHWI draw predicates");
    const D3D12_RANGE no_reads{0, 0};
    void* mapped = nullptr;
    if (FAILED(predicate_values->Map(0, &no_reads, &mapped))) return false;
    const UINT64 values[] = {0, 1};
    std::memcpy(mapped, values, sizeof(values));
    predicate_values->Unmap(0, nullptr);

    for (auto& control : controls) {
        if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&control.allocator))) ||
            FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, control.allocator.Get(), nullptr,
                                             IID_PPV_ARGS(&control.list))) ||
            FAILED(control.list->Close())) return false;
    }
    return true;
}

UINT64 predicate_offset(unsigned slot, mhwi::EquipmentDrawPass pass) {
    return (UINT64(slot) * 2 + (pass == mhwi::EquipmentDrawPass::color ? 1 : 0)) * sizeof(UINT64);
}

mhwi::equipment::EquippedSlotCatalogue catalogue;
#include "equipped_meshes.inc"
std::atomic<bool> equipment_reader_ready{false};
void refresh_equipment(); // Caller holds state_mutex.

std::shared_ptr<WeightPair> record_weight(const PairKey& key, mhwi::EquipmentDrawPass pass,
                                          DrawTarget target, const std::shared_ptr<mhwi::VerifiedMeshStream>& vertices,
                                          const SampledRecord& record, size_t prefix) {
    auto found = pending.find(key);
    if (pass != mhwi::EquipmentDrawPass::forward && found != pending.end()) {
        auto pair = found->second.lock();
        pending.erase(found);
        if (pair && pair->first_pass != pass) {
            // The copied view includes weights, UVs and other attributes from this exact upload.
            if (pair->target != target || pair->sampled_frame != frame || pair->vertex_prefix != prefix ||
                pair->revision != record.revision || pair->vertex_source.stream.lock() != vertices ||
                pair->vertex_source.generation != vertices->generation) return {};
            return pair;
        }
    }

    const auto completed = fence->GetCompletedValue();
    auto slot = shape_slots.acquire(completed);
    if (!slot) {
        log("fallback reason=weight_slots completed=%llu\n", completed);
        return {};
    }
    const auto& preview = *record.preview;
    const auto& bytes = vertices->record_vertices.at(preview.record_draw);
    if (!write_equipment_vertices(*slot, bytes, preview.data.geometry.stride, preview.data.keys, record.weights, prefix))
        return {};
    auto pair = std::make_shared<WeightPair>(WeightPair{std::move(slot), pass});
    pair->generation = record.wear;
    pair->part = target.first;
    pair->target = target;
    pair->vertex_prefix = prefix;
    pair->revision = record.revision;
    pair->record_weights = record.weights;
    pair->sampled_frame = frame;
    pair->vertex_source = {vertices, vertices->generation};
    if (pass != mhwi::EquipmentDrawPass::forward) pending[key] = pair;
    return pair;
}

struct ListState {
    Pipeline* pipeline = nullptr;
    Root* root = nullptr;
    // VS b3 is the direct CBV at parameter 21 in the sampled MHWI root signature.
    D3D12_GPU_VIRTUAL_ADDRESS parameter21 = 0;
    D3D12_GPU_VIRTUAL_ADDRESS parameter12 = 0; // VS b3 in the leg depth root signature.
    D3D12_GPU_VIRTUAL_ADDRESS parameter5 = 0; // VS b3 in the leather depth root signature.
    std::optional<UINT> model_parameter;
    unsigned cbv_writes = 0;
    bool has_reset = false;
    UINT64 recording = 0;
    Queue* last_queue = nullptr;
    bool predicated = false;
    SIZE_T dsv = 0;
    D3D12_INDEX_BUFFER_VIEW index{};
    D3D12_VERTEX_BUFFER_VIEW vertex{};
    std::vector<mhwi::MeshUpload> mesh_uploads;
    mhwi::VertexB1 b1;
    std::vector<Candidate> candidates;
};
std::unordered_map<ID3D12CommandList*, ListState> lists;
std::unordered_map<D3D12_GPU_VIRTUAL_ADDRESS, std::weak_ptr<mhwi::VerifiedMeshStream>> mesh_resources;
unsigned frame_candidates = 0;
unsigned frame_pairs = 0;
UINT64 submission_id = 0;
UINT64 recordings = 0;
IDXGISwapChain* observed_chain = nullptr;

// Slots follow the ID3D12GraphicsCommandList C vtable in the Windows SDK.
using Release = Method<2, ULONG, List>;
using Reset = Method<10, HRESULT, List, ID3D12CommandAllocator*, Pipeline*>;
using Clear = Method<11, void, List, Pipeline*>;
using Draw = Method<13, void, List, UINT, UINT, UINT, INT, UINT>;
using CopyBuffer = Method<15, void, List, ID3D12Resource*, UINT64, ID3D12Resource*, UINT64, UINT64>;
using CopyResource = Method<17, void, List, ID3D12Resource*, ID3D12Resource*>;
using SetVertices = Method<44, void, List, UINT, UINT, const D3D12_VERTEX_BUFFER_VIEW*>;

void remember_mesh_upload(List* list, ID3D12Resource* destination, UINT64 destination_offset,
                          ID3D12Resource* source, UINT64 source_offset, UINT64 bytes) {
    if (!destination || !mhwi::is_mesh_buffer(destination->GetDesc())) return;
#ifdef MHWI_RENDER_CANDIDATE
    if(std::none_of(mhwi::draw_geometry.begin(),mhwi::draw_geometry.end(),[&](const auto& g){return g.ib_bytes==destination->GetDesc().Width;}))return;
#endif
    std::lock_guard lock(state_mutex);
    const auto resource = mesh_resources.find(destination->GetGPUVirtualAddress());
    if (resource == mesh_resources.end()) return;
    auto proof = resource->second.lock();
    if (!proof) return;
    lists[list].mesh_uploads.push_back({ComPtr<ID3D12Resource>(destination), ComPtr<ID3D12Resource>(source),
                                       std::move(proof), destination_offset, source_offset, bytes});
}

void STDMETHODCALLTYPE copy_buffer(List* list, ID3D12Resource* destination, UINT64 destination_offset,
                                   ID3D12Resource* source, UINT64 source_offset, UINT64 bytes) {
    CopyBuffer::original(list)(list, destination, destination_offset, source, source_offset, bytes);
    remember_mesh_upload(list, destination, destination_offset, source, source_offset, bytes);
}

void STDMETHODCALLTYPE copy_resource(List* list, ID3D12Resource* destination, ID3D12Resource* source) {
    CopyResource::original(list)(list, destination, source);
    remember_mesh_upload(list, destination, 0, source, 0, destination->GetDesc().Width);
}

void STDMETHODCALLTYPE set_vertices(List* list, UINT start, UINT count, const D3D12_VERTEX_BUFFER_VIEW* views) {
    SetVertices::original(list)(list, start, count, views);
    if (!start && count) {
        std::lock_guard lock(state_mutex);
        lists[list].vertex = views ? views[0] : D3D12_VERTEX_BUFFER_VIEW{};
    }
}

using SetPipeline = Method<25, void, List, Pipeline*>;
using Bundle = Method<27, void, List, List*>;
using SetRoot = Method<30, void, List, Root*>;
using SetCbv = Method<38, void, List, UINT, D3D12_GPU_VIRTUAL_ADDRESS>;
using SetIndex = Method<43, void, List, const D3D12_INDEX_BUFFER_VIEW*>;
using SetTargets = Method<46, void, List, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE*, BOOL,
                          const D3D12_CPU_DESCRIPTOR_HANDLE*>;
using SetPredicate = Method<55, void, List, ID3D12Resource*, UINT64, D3D12_PREDICATION_OP>;
using Indirect = Method<59, void, List, ID3D12CommandSignature*, UINT, ID3D12Resource*, UINT64,
                        ID3D12Resource*, UINT64>;
using Submit = Method<10, void, Queue, UINT, ID3D12CommandList* const*>;
using Present = Method<8, HRESULT, IDXGISwapChain, UINT, UINT>;

#ifdef MHWI_RENDER_CANDIDATE
namespace route {
using Close=Method<9,HRESULT,List>;
constexpr GUID layoutTag{0x2c156cc9,0xedf7,0x4410,{0xaf,0x43,0x87,0x83,0x83,0x29,0xb1,0x69}};
void STDMETHODCALLTYPE actual(List*,UINT,UINT,UINT,INT,UINT);
void STDMETHODCALLTYPE execute(Queue*,UINT,ID3D12CommandList*const*);
HRESULT STDMETHODCALLTYPE closeList(List*);
uint64_t listGeneration(List*);
void endList(List*,uint64_t);
bool accepting();
void stop(const char*);
void status();
}
#endif
void reset_state(List* list, Pipeline* pipeline
#ifdef MHWI_RENDER_CANDIDATE
                 ,std::optional<UINT64> previous={}
#endif
                 ) {
    std::lock_guard lock(state_mutex);
    auto& state = lists[list];
#ifdef MHWI_RENDER_CANDIDATE
    if(previous && state.recording!=*previous){route::stop("reset_generation_changed");return;}
#endif
    const auto queue = state.last_queue;
    state = {};
    state.last_queue = queue;
    state.recording = ++recordings;
    state.pipeline = pipeline;
    state.has_reset = true;
    state.b1.reset();
}

HRESULT STDMETHODCALLTYPE reset(List* list, ID3D12CommandAllocator* allocator, Pipeline* pipeline) {
#ifdef MHWI_RENDER_CANDIDATE
    auto previous=route::listGeneration(list);
#endif
    const auto result = Reset::original(list)(list, allocator, pipeline);
#ifdef MHWI_RENDER_CANDIDATE
    if(SUCCEEDED(result)){route::endList(list,previous);reset_state(list,pipeline,previous);}
#else
    if (SUCCEEDED(result)) reset_state(list, pipeline);
#endif
    return result;
}

ULONG STDMETHODCALLTYPE release_list(List* list) {
    UINT64 recording = 0;
    {
        std::lock_guard lock(state_mutex);
        const auto entry = lists.find(list);
        if (entry != lists.end()) recording = entry->second.recording;
    }
    const auto references = Release::original(list)(list);
    if (!references && recording) {
#ifdef MHWI_RENDER_CANDIDATE
        route::endList(list,recording);
#endif
        std::lock_guard lock(state_mutex);
        const auto entry = lists.find(list);
        if (entry != lists.end() && entry->second.recording == recording) lists.erase(entry);
    }
    return references;
}

void STDMETHODCALLTYPE clear(List* list, Pipeline* pipeline) {
    Clear::original(list)(list, pipeline);
    std::lock_guard lock(state_mutex);
    auto& state = lists[list];
    auto candidates = std::move(state.candidates);
    auto mesh_uploads = std::move(state.mesh_uploads);
    const auto recording = state.recording;
    const auto queue = state.last_queue;
    state = {};
    state.recording = recording;
    state.last_queue = queue;
    state.candidates = std::move(candidates);
    state.mesh_uploads = std::move(mesh_uploads);
    state.pipeline = pipeline;
    state.has_reset = true;
    state.b1.reset();
}

void STDMETHODCALLTYPE set_pipeline(List* list, Pipeline* pipeline) {
    SetPipeline::original(list)(list, pipeline);
    std::lock_guard lock(state_mutex);
    lists[list].pipeline = pipeline;
}

void STDMETHODCALLTYPE set_root(List* list, Root* root) {
    SetRoot::original(list)(list, root);
    std::lock_guard lock(state_mutex);
    auto& state = lists[list];
    if (state.root != root) {
        state.root = root;
        state.parameter21 = 0;
        state.parameter12 = 0;
        state.parameter5 = 0;
        state.cbv_writes = 0;
    }
    state.b1.set_signature(reinterpret_cast<std::uintptr_t>(root), metadata<UINT>(root, root_tag));
    state.model_parameter = root && root == startup_root ? std::optional<UINT>{21} : metadata<UINT>(root, model_root_tag);
}

void STDMETHODCALLTYPE set_cbv(List* list, UINT parameter, D3D12_GPU_VIRTUAL_ADDRESS address) {
    SetCbv::original(list)(list, parameter, address);
    std::lock_guard lock(state_mutex);
    auto& state = lists[list];
    ++state.cbv_writes;
    if (parameter == 21) state.parameter21 = address;
    if (parameter == 12) state.parameter12 = address;
    if (parameter == 5) state.parameter5 = address;
    state.b1.set_cbv(parameter, address);
}

void lose_history(List* list, bool keep_recording_state) {
    std::lock_guard lock(state_mutex);
    auto& state = lists[list];
    auto candidates = std::move(state.candidates);
    auto mesh_uploads = std::move(state.mesh_uploads);
    const auto recording = state.recording;
    const auto queue = state.last_queue;
    const bool has_reset = keep_recording_state && state.has_reset;
    const bool predicated = keep_recording_state && state.predicated;
    // ExecuteIndirect can change CBV arguments, but cannot bind a root signature.
    const auto model_parameter = keep_recording_state ? state.model_parameter : std::nullopt;
    state = {};
    state.model_parameter = model_parameter;
    state.recording = recording;
    state.last_queue = queue;
    state.has_reset = has_reset;
    state.predicated = predicated;
    state.candidates = std::move(candidates);
    state.mesh_uploads = std::move(mesh_uploads);
}

void STDMETHODCALLTYPE execute_bundle(List* list, List* bundle) {
    Bundle::original(list)(list, bundle);
    lose_history(list, false);
}

void STDMETHODCALLTYPE execute_indirect(List* list, ID3D12CommandSignature* signature, UINT count,
                                        ID3D12Resource* arguments, UINT64 offset,
                                        ID3D12Resource* counter, UINT64 counter_offset) {
    Indirect::original(list)(list, signature, count, arguments, offset, counter, counter_offset);
    // Indirect arguments can reset bindings. The recording origin and predication survive.
    lose_history(list, true);
}

void STDMETHODCALLTYPE set_index(List* list, const D3D12_INDEX_BUFFER_VIEW* view) {
    SetIndex::original(list)(list, view);
    std::lock_guard lock(state_mutex);
    lists[list].index = view ? *view : D3D12_INDEX_BUFFER_VIEW{};
}

void STDMETHODCALLTYPE set_targets(List* list, UINT count, const D3D12_CPU_DESCRIPTOR_HANDLE* rt,
                                   BOOL contiguous, const D3D12_CPU_DESCRIPTOR_HANDLE* dsv) {
    SetTargets::original(list)(list, count, rt, contiguous, dsv);
    std::lock_guard lock(state_mutex);
    lists[list].dsv = dsv ? dsv->ptr : 0;
}

void STDMETHODCALLTYPE set_predicate(List* list, ID3D12Resource* buffer, UINT64 offset, D3D12_PREDICATION_OP op) {
    SetPredicate::original(list)(list, buffer, offset, op);
    std::lock_guard lock(state_mutex);
    lists[list].predicated = buffer != nullptr;
}

void STDMETHODCALLTYPE draw(List* list, UINT indices, UINT instances, UINT start, INT base, UINT first) {
    UINT64 gate_offset = 0;
    D3D12_VERTEX_BUFFER_VIEW original_vertex{}, deformed_vertex{};
    {
        std::lock_guard lock(state_mutex);
        auto& state = lists[list];
        const SampledRecord* record = nullptr;
        DrawTarget record_target{};
        std::array<mhwi::MeshBinding, 2> record_bindings{};
        UINT prefix{};
        if (instances == 1 && !first) for (const auto& [target, sample] : frame_records) {
            const auto& preview = *sample.preview;
            if (preview.revision != sample.revision) continue;
            const auto view = mhwi::record_view(preview.data.geometry, state.vertex, state.index, indices, start, base);
            if (!view) continue;
            const auto v = mesh_resources.find(view->vb_resource), i = mesh_resources.find(view->ib_resource);
            if (v == mesh_resources.end() || i == mesh_resources.end()) continue;
            const auto vb = v->second.lock(), ib = i->second.lock();
            const auto id = preview.record_draw;
            if (!vb || !ib || !vb->ready() || !ib->ready() ||
                !vb->record_vertices.count(id) || !ib->record_indices.count(id)) continue;
            if (record) { record = nullptr; break; }
            record = &sample;
            record_target = target;
            record_bindings = {mhwi::MeshBinding{vb,vb->generation}, mhwi::MeshBinding{ib,ib->generation}};
            prefix = view->prefix;
        }
        if (record ||
            (!saw_draw && state.pipeline && state.root && state.cbv_writes)) {
            saw_draw = true;
            log("draw list=%p pso=%p root=%p reset=%d cbv_writes=%u slot21=0x%llx indices=%u instances=%u start=%u base=%d first=%u\n",
                static_cast<void*>(list), static_cast<void*>(state.pipeline), static_cast<void*>(state.root),
                state.has_reset, state.cbv_writes, state.parameter21, indices, instances, start, base, first);
        }
        if (record) {
            const auto pipeline = metadata<DrawPipeline>(state.pipeline, pipeline_tag);
            const auto pass = pipeline ? pipeline->pass : mhwi::EquipmentDrawPass::none;
            if (output.load() != INVALID_HANDLE_VALUE && frame % 120 == 0)
                log("record_binding frame=%llu part=%u lod0=%u physical=%u pass=%d family=%d vb=0x%llx ib=0x%llx prefix=%u stride=%u start=%u count=%u base=%d\n",
                    frame+1, record_target.first, record_target.second, record->preview->data.geometry.record,
                    static_cast<int>(pass), pipeline ? static_cast<int>(pipeline->family) : -1,
                    state.vertex.BufferLocation, state.index.BufferLocation, prefix, state.vertex.StrideInBytes,
                    start, indices, base);
            log("classification pso_seen=%d pass=%d b1=%d addr=0x%llx dsv=0x%llx index=0x%llx b3=0x%llx\n",
                pipeline.has_value(), static_cast<int>(pass), static_cast<int>(state.b1.binding().state),
                state.b1.binding().address, static_cast<unsigned long long>(state.dsv), state.index.BufferLocation, state.parameter21);
            if (pass != mhwi::EquipmentDrawPass::none) {
                PairKey key{state.dsv, state.index.BufferLocation + UINT64(start) * 2, state.parameter21,
                                  state.index.SizeInBytes, state.index.Format};
                const auto binding = state.b1.binding();
                std::shared_ptr<WeightPair> pair;
                const auto vertices = record_bindings[0].stream.lock();
                const bool leg_depth = pipeline->family == mhwi::ShaderFamily::leg && pass == mhwi::EquipmentDrawPass::depth;
                const bool slot5_depth = pipeline->family == mhwi::ShaderFamily::equipment_depth_slot5;
                if (leg_depth)
                    std::get<2>(key) = state.parameter12;
                if (slot5_depth) std::get<2>(key) = state.parameter5;
                const UINT owner_slot = slot5_depth ? 5u : leg_depth ? 12u : 21u;
                // Some depth roots predate observation. The verified shader's
                // observed direct CBV must also pair with the color CBModel.
                const bool owner_layout = state.model_parameter.value_or(pipeline->model_parameter) == owner_slot ||
                    (!state.model_parameter && pipeline->model_parameter == UINT_MAX && (slot5_depth || leg_depth));
                if (can_submit_weights && predicates_ready && state.last_queue == target_queue.Get() &&
                    record->requested && pipeline->record_layout && owner_layout && vertices &&
                    state.has_reset && !state.predicated && (state.dsv || pass == mhwi::EquipmentDrawPass::forward)) {
                    pair = record_weight(key, pass, record_target, vertices, *record, prefix);
                    if (pair) {
                        gate_offset = predicate_offset(*pair->slot, pass);
                        original_vertex = state.vertex;
                        deformed_vertex = {equipment_vertices[*pair->slot].buffer->GetGPUVirtualAddress(),
                                           prefix + record->preview->data.geometry.vertices * state.vertex.StrideInBytes,
                                           state.vertex.StrideInBytes};
                    }
                }
                state.candidates.push_back({pass, key, binding, std::move(pair), state.recording, false, record_bindings});
            }
        }
    }
    if (!deformed_vertex.BufferLocation) {
        Draw::original(list)(list, indices, instances, start, base, first);
        return;
    }
    SetPredicate::original(list)(list, predicates.Get(), gate_offset, D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
    Draw::original(list)(list, indices, instances, start, base, first);
    SetPredicate::original(list)(list, predicates.Get(), gate_offset, D3D12_PREDICATION_OP_EQUAL_ZERO);
    SetVertices::original(list)(list, 0, 1, &deformed_vertex);
    Draw::original(list)(list, indices, instances, start, base, first);
    SetVertices::original(list)(list, 0, 1, &original_vertex);
    SetPredicate::original(list)(list, nullptr, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
    mhwi::write_draw_predicates(list, predicates.Get(), predicate_values.Get(), gate_offset, 1, false);
}

constexpr unsigned pair_capacity = weight_slots; // Each simultaneously recorded geometry needs one fence lease.
struct ObservedTarget {
    uint64_t wear;
    std::array<mhwi::MeshBinding, 2> mesh;
};
std::map<DrawTarget, ObservedTarget> observed_targets;
TargetSet ambiguous_targets;
struct PredicateRange { unsigned slot, count; };
using EnabledSlots = std::array<std::optional<PredicateRange>, pair_capacity>;
Control* record_control(const EnabledSlots& enabled, bool initialize) {
    const auto completed = fence->GetCompletedValue();
    if (completed == UINT64_MAX) return nullptr;
    for (auto& control : controls) {
        if (control.last_submission > completed) continue;
        if (FAILED(control.allocator->Reset()) ||
            FAILED(Reset::original(control.list.Get())(control.list.Get(), control.allocator.Get(), nullptr))) {
            control.last_submission = UINT64_MAX;
            continue;
        }
        auto* list = control.list.Get();
        if (initialize)
            mhwi::write_draw_predicates(list, predicates.Get(), predicate_values.Get(), 0, weight_slots * 2, false);
        for (auto slot : enabled) if (slot)
            mhwi::write_draw_predicates(list, predicates.Get(), predicate_values.Get(),
                                         predicate_offset(slot->slot, mhwi::EquipmentDrawPass::depth), slot->count, true);
        if (SUCCEEDED(list->Close())) return &control;
        control.last_submission = UINT64_MAX;
    }
    return nullptr;
}

// A forward draw owns one predicate. A depth/color pair shares a lease and needs matching DSVs.
bool find_visible_draws(const std::vector<Candidate>& candidates, std::size_t first, std::size_t& second) {
    second = first;
    const auto& depth = candidates[first];
    const auto& [dsv, index, b3, index_size, index_format] = depth.key;
    if (!index || !b3 || !index_size || index_format == DXGI_FORMAT_UNKNOWN) return false;
    if (depth.pass == mhwi::EquipmentDrawPass::forward) {
        return std::count_if(candidates.begin(), candidates.end(),
            [&](const auto& candidate) { return candidate.key == depth.key; }) == 1;
    }
    if (depth.pass != mhwi::EquipmentDrawPass::depth || !dsv) return false;

    unsigned matches = 0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i].key != depth.key) continue;
        ++matches;
        if (i > first && candidates[i].pass == mhwi::EquipmentDrawPass::color) second = i;
    }
    return matches == 2 && second > first;
}

void STDMETHODCALLTYPE submit(Queue* queue, UINT count, ID3D12CommandList* const* command_lists) {
    const auto next = Submit::original(queue);
    static thread_local bool forwarding = false;
    if (forwarding) {
        next(queue, count, command_lists);
        return;
    }
    std::unique_lock lock(state_mutex);
    std::vector<Candidate> batch;
    std::vector<mhwi::MeshUpload> uploads;
    for (UINT i = 0; i < count; ++i) {
        const auto entry = lists.find(command_lists[i]);
        if (entry == lists.end()) continue;
        entry->second.last_queue = queue;
        batch.insert(batch.end(), entry->second.candidates.begin(), entry->second.candidates.end());
        const auto& recorded = entry->second.mesh_uploads;
        uploads.insert(uploads.end(), recorded.begin(), recorded.end());
    }
    // The capture layer also submits its own internal direct lists.
    // Lists with no equipment candidates never touch the predicate or weight slots.
    lock.unlock();
    if (batch.empty() && uploads.empty()) {
        next(queue, count, command_lists);
        return;
    }
    std::lock_guard submit_lock(submission_mutex);
    lock.lock();

    std::unordered_map<mhwi::VerifiedMeshStream*, bool> matching_uploads;
    for (const auto& copy : uploads) {
        copy.proof->completion.Reset();
        ++copy.proof->generation;
        matching_uploads[copy.proof.get()] = mhwi::verify_record_copy(copy);
    }

    using PairPositions = std::pair<std::size_t, std::size_t>;
    std::vector<PairPositions> pairs;
    std::array<PairPositions, pair_capacity> selected{};
    unsigned eligible = 0;
    const bool references = std::any_of(batch.begin(), batch.end(), [](const auto& c) { return !!c.weight; });
    if (references) refresh_equipment();
    const auto player = catalogue.snapshot.player;
    for (std::size_t i = 0; i < batch.size(); ++i) {
        std::size_t color = 0;
        if (!find_visible_draws(batch, i, color)) continue;
        pairs.emplace_back(i, color);
        const auto& weight = batch[i].weight;
        const auto owner = weight && weight->part ? attachments[weight->part - 1].snapshot.owner : player;
        if (weight && !draw_belongs_to(std::get<2>(batch[i].key), owner)) continue;
        // A wear can change between recording and submission. Only current
        // pairs participate in ambiguity checks and atomic group availability.
        if (!weight || weight->sampled_frame != frame) continue;
        const auto generation = weight->part ? attachments[weight->part - 1].generation : catalogue.generation;
        if (weight->generation != generation) continue;
        if (!weight->record_weights.empty()) {
            const auto it = frame_records.find(weight->target);
            if (it == frame_records.end() || it->second.preview->revision != weight->revision) continue;
        }
        if (weight == batch[color].weight && batch[i].mesh[0].current() && batch[i].mesh[1].current() &&
               batch[color].mesh[0].current() && batch[color].mesh[1].current()) {
            if (eligible < selected.size()) selected[eligible] = pairs.back();
            ++eligible;
        }
    }
    unsigned selected_count = eligible <= pair_capacity ? eligible : 0;
    TargetSet available, ambiguous;
    for (unsigned i = 0; i < selected_count; ++i) {
        const auto& weight = batch[selected[i].first].weight;
        if (!available.insert(weight->target).second) ambiguous.insert(weight->target);
    }
    ambiguous_targets.insert(ambiguous.begin(), ambiguous.end());
    EnabledSlots enabled{};
    unsigned ready = 0;
    for (unsigned i = 0; i < selected_count; ++i) {
        const auto& weight = batch[selected[i].first].weight;
        if (ambiguous.count(weight->target)) continue;
        selected[ready++] = selected[i];
    }
    selected_count = ready;
    for (unsigned i = 0; i < selected_count; ++i) {
        const auto& weight = batch[selected[i].first].weight;
        enabled[i] = PredicateRange{*weight->slot, weight->first_pass == mhwi::EquipmentDrawPass::forward ? 1u : 2u};
    }

    if (can_submit_weights && !target_queue && !pairs.empty() && queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
        target_queue = queue;
        log("inferred target_graphics_queue=%p from native pair\n", static_cast<void*>(queue));
    }
    const bool target = queue == target_queue.Get();
    const bool changed_queue = references && last_signaling_queue && last_signaling_queue.Get() != queue;
    if (changed_queue) {
        // Original recording affinity changed. Retire previously recorded work in order.
        can_submit_weights = false;
        runtime_ready.store(false);
        log("fallback reason=queue_affinity_changed\n");
    }

    const bool initialize = can_submit_weights && target && !predicates_ready;
    const bool needs_control = can_submit_weights && target && (initialize || enabled[0]);
    const auto previous_fence = fence_value;
    lock.unlock();
    // RenderDoc can create or release lists during execution and capture.
    // Serialize queue submission without holding the recording-state lock.
    forwarding = true;
    if (changed_queue && FAILED(queue->Wait(fence.Get(), previous_fence))) log("queue wait failed\n");
    Control* control = needs_control ? record_control(enabled, initialize) : nullptr;
    if (control) {
        ID3D12CommandList* prologue = control->list.Get();
        next(queue, 1, &prologue);
        for (std::size_t i = 0; i < enabled.size() && enabled[i]; ++i) {
            const auto& [depth, color] = selected[i];
            batch[depth].applied = batch[color].applied = true;
        }
    }

    next(queue, count, command_lists);
    ComPtr<ID3D12Fence> upload_done;
    if (std::any_of(matching_uploads.begin(), matching_uploads.end(), [](const auto& item) { return item.second; })) {
        ComPtr<ID3D12Device> device;
        if (FAILED(queue->GetDevice(IID_PPV_ARGS(&device))) ||
            FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&upload_done))) ||
            FAILED(queue->Signal(upload_done.Get(), 1))) {
            upload_done.Reset();
            log("fallback reason=mesh_upload_fence\n");
        }
    }
    const bool signaled = !(references || control) || SUCCEEDED(queue->Signal(fence.Get(), previous_fence + 1));
    forwarding = false;
    lock.lock();
    if (control && signaled) for (unsigned i = 0; i < selected_count; ++i) {
        const auto& c = batch[selected[i].first];
        const auto& w = *c.weight;
        if (w.sampled_frame == frame &&
            !observed_targets.emplace(w.target, ObservedTarget{w.generation, c.mesh}).second)
            ambiguous_targets.insert(w.target);
    }
    if (upload_done) {
        for (auto [proof, matches] : matching_uploads) {
            if (!matches) continue;
            proof->completion = upload_done;
            log("mesh verified address=0x%llx queue=%d\n", proof->address, queue->GetDesc().Type);
        }
    }
    if (control && initialize) predicates_ready = true;
    if (references || control) {
        const auto value = previous_fence + 1;
        const auto retire = signaled ? value : UINT64_MAX;
        if (signaled) {
            fence_value = value;
            last_signaling_queue = queue;
        }
        else {
            can_submit_weights = false;
            runtime_ready.store(false);
            log("fallback reason=queue_signal_failed\n");
        }
        if (control) control->last_submission = retire;
        for (const auto& candidate : batch) {
            const auto& weight = candidate.weight;
            if (!weight) continue;
            const auto found = pending.find(candidate.key);
            if (found != pending.end() && found->second.lock() == weight) pending.erase(found);
            shape_slots.submitted(*weight->slot, retire);
        }
        if (!control && enabled[0]) log("fallback reason=control_list_unavailable\n");
    }
    if (!batch.empty()) {
        const auto id = ++submission_id;
        for (const auto& candidate : batch) {
            const auto [dsv, index, b3, index_size, index_format] = candidate.key;
            const auto gate = candidate.weight ? predicate_offset(*candidate.weight->slot, candidate.pass) : 0;
            log("submit_candidate batch=%llu recording=%llu pass=%d dsv=0x%llx index=0x%llx size=%u format=%d b3=0x%llx original_b1=%d instrumented=%d predicate_offset=%llu applied=%d\n",
                id, candidate.recording, static_cast<int>(candidate.pass), static_cast<unsigned long long>(dsv), index, index_size,
                static_cast<int>(index_format), b3, static_cast<int>(candidate.b1.state),
                candidate.weight != nullptr, gate, candidate.applied);
        }
        unsigned depth_color_pairs = 0;
        for (const auto& [depth, color] : pairs) {
            const auto& c = batch[color];
            const auto& d = batch[depth];
            const auto b3 = std::get<2>(c.key);
            const bool shared = c.weight && c.weight == d.weight;
            if (shared && !c.weight->record_weights.empty()) {
                const auto& w = *c.weight;
                log("record frame=%llu batch=%llu part=%u lod0=%u generation=%llu revision=%llu slot=%u keys=%zu pass=%d applied=%d\n",
                    frame+1, id, w.part, w.target.second, w.generation, w.revision, *w.slot,
                    w.record_weights.size(), static_cast<int>(d.pass), c.applied && d.applied);
                for (size_t k = 0; k < w.record_weights.size(); ++k)
                    log("record_weight slot=%u key=%zu value=%.9g\n", *w.slot, k, double(w.record_weights[k]));
            }
            if (depth == color) continue;
            ++depth_color_pairs;
            const auto sampled_weight = [&](std::size_t i) {
                return shared ? double(c.weight->sampled_weight(i)) : 0.0;
            };
            log("pair frame=%llu batch=%llu queue=%p b3=0x%llx original_depth_b1=%d original_color_b1=%d shared=%d applied=%d weight=%.9g weight_b=%.9g weight_c=%.9g weight_d=%.9g index=0x%llx\n",
                frame + 1, id, static_cast<void*>(queue), b3, static_cast<int>(d.b1.state), static_cast<int>(c.b1.state),
                shared, c.applied && d.applied,
                sampled_weight(0), sampled_weight(1), sampled_weight(2), sampled_weight(3), std::get<1>(c.key));
        }
        log("submit batch=%llu candidates=%zu pairs=%u eligible=%u\n", id, batch.size(), depth_color_pairs, eligible);
        if (references && (!control || !enabled[0])) {
            const char* reason = !target ? "different_queue" :
                eligible > 1 ? "ambiguous_pairs" : eligible == 0 ? "no_eligible_pair" : "not_enabled";
            log("submit_fallback batch=%llu reason=%s\n", id, reason);
        }
        frame_candidates += static_cast<unsigned>(batch.size());
        frame_pairs += depth_color_pairs;
    }
}

void sample_verified_draws() {
    TargetSet observed;
    for (const auto& [target, proof] : observed_targets)
        if (!ambiguous_targets.count(target) && equipment_catalogue(target.first).generation == proof.wear &&
            proof.mesh[0].current() && proof.mesh[1].current()) observed.insert(target);
    sample_equipment_weights(observed);
    observed_targets.clear();
    ambiguous_targets.clear();
    pending.clear();
}

HRESULT STDMETHODCALLTYPE present(IDXGISwapChain* chain, UINT interval, UINT flags) {
    if (chain == observed_chain && !(flags & DXGI_PRESENT_TEST)) {
        std::lock_guard submit_lock(submission_mutex);
        std::lock_guard lock(state_mutex);
        ++frame;
        refresh_equipment();
#ifndef MHWI_RENDER_CANDIDATE
        sample_verified_draws();
#endif
        for (auto entry = pending.begin(); entry != pending.end();) {
            if (entry->second.expired()) entry = pending.erase(entry);
            else ++entry;
        }
        if (frame_candidates || frame == 1)
            log("present frame=%llu candidates=%u pairs=%u\n", frame, frame_candidates, frame_pairs);
        frame_candidates = frame_pairs = 0;
    }
    const auto result = Present::original(chain)(chain, interval, flags);
    if (chain == observed_chain && (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET)) {

        {
            std::lock_guard lock(state_mutex);
            can_submit_weights = false;
        }
        runtime_ready.store(false);
        ComPtr<ID3D12Device> device;
        const auto reason = SUCCEEDED(chain->GetDevice(IID_PPV_ARGS(&device))) ? device->GetDeviceRemovedReason() : result;
        log("present device_removed hr=0x%08lx reason=0x%08lx\n",
            static_cast<unsigned long>(result), static_cast<unsigned long>(reason));
    }
    return result;
}

using CreateList = Method<12, HRESULT, ID3D12Device, UINT, D3D12_COMMAND_LIST_TYPE,
                          ID3D12CommandAllocator*, Pipeline*, REFIID, void**>;
using CreatePipeline = Method<10, HRESULT, ID3D12Device, const D3D12_GRAPHICS_PIPELINE_STATE_DESC*, REFIID, void**>;
using CreateRoot = Method<16, HRESULT, ID3D12Device, UINT, const void*, SIZE_T, REFIID, void**>;
using CreateCommitted = Method<27, HRESULT, ID3D12Device, const D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS,
                               const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES, const D3D12_CLEAR_VALUE*,
                               REFIID, void**>;

#ifdef MHWI_RENDER_CANDIDATE
using CreateQueue=Method<8,HRESULT,ID3D12Device,const D3D12_COMMAND_QUEUE_DESC*,REFIID,void**>;
HRESULT STDMETHODCALLTYPE create_queue(ID3D12Device* device,const D3D12_COMMAND_QUEUE_DESC* desc,REFIID iid,void** out){
    auto status=CreateQueue::original(device)(device,desc,iid,out);
    if(SUCCEEDED(status) && out && *out){
        ComPtr<Queue> q;
        const auto query=static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&q));
        if(FAILED(query))startup::diagnostic("candidate queue_interface hr=0x%08lx\n",static_cast<unsigned long>(query));
        if(FAILED(query) ||
           !Submit::install(q.Get(),route::execute))route::stop("unobserved_queue_interface");
    }
    return status;
}
#endif
HRESULT STDMETHODCALLTYPE create_committed(ID3D12Device* device, const D3D12_HEAP_PROPERTIES* heap,
                                            D3D12_HEAP_FLAGS flags, const D3D12_RESOURCE_DESC* desc,
                                            D3D12_RESOURCE_STATES initial, const D3D12_CLEAR_VALUE* clear_value,
                                            REFIID iid, void** result) {
    const auto status = CreateCommitted::original(device)(device, heap, flags, desc, initial, clear_value, iid, result);
    if (SUCCEEDED(status) && result && *result && heap && heap->Type == D3D12_HEAP_TYPE_DEFAULT && desc && mhwi::is_mesh_buffer(*desc)) {
        ComPtr<ID3D12Resource> buffer;
        if (SUCCEEDED(static_cast<IUnknown*>(*result)->QueryInterface(IID_PPV_ARGS(&buffer)))) {
            const auto marker = Microsoft::WRL::Make<mhwi::MeshResourceMarker>();
            if (marker && SUCCEEDED(buffer->SetPrivateDataInterface(committed_mesh_tag, marker.Get()))) {
                marker->proof->address = buffer->GetGPUVirtualAddress();
                std::lock_guard lock(state_mutex);
                for (auto entry = mesh_resources.begin(); entry != mesh_resources.end();) {
                    if (entry->second.expired()) entry = mesh_resources.erase(entry);
                    else ++entry;
                }
                mesh_resources[marker->proof->address] = marker->proof;
            }
        }
    }
    return status;
}

HRESULT STDMETHODCALLTYPE create_pipeline(ID3D12Device* device, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* desc,
                                           REFIID iid, void** result) {
    const auto status = CreatePipeline::original(device)(device, desc, iid, result);
    if (SUCCEEDED(status) && desc && result && *result) {
        Pipeline* pipeline = nullptr;
        if (SUCCEEDED(static_cast<IUnknown*>(*result)->QueryInterface(IID_PPV_ARGS(&pipeline)))) {
#ifdef MHWI_RENDER_CANDIDATE
            const auto& layout=desc->InputLayout;
            bool previousSlotZero=false;UINT ok=0,positions=0;
            for(UINT i=0;layout.pInputElementDescs && i<layout.NumElements;++i){
                const auto& e=layout.pInputElementDescs[i];
                if(e.SemanticName && !_stricmp(e.SemanticName,"POSITION") && e.SemanticIndex==0){
                    ++positions;
                    ok=e.InputSlot==0 && e.Format==DXGI_FORMAT_R32G32B32_FLOAT &&
                       e.InputSlotClass==D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA && !e.InstanceDataStepRate &&
                       (e.AlignedByteOffset==0 || (!previousSlotZero && e.AlignedByteOffset==D3D12_APPEND_ALIGNED_ELEMENT));
                }
                previousSlotZero|=e.InputSlot==0;
            }
            ok=ok && positions==1;
            pipeline->SetPrivateData(route::layoutTag,sizeof(ok),&ok);
            pipeline->Release();return status;
#endif
            auto family = mhwi::ShaderFamily::standard;
            const auto pass = mhwi::classify_equipment_pipeline(*desc, family);
            if (pass != mhwi::EquipmentDrawPass::none) {
                const auto* inputs = desc->InputLayout.pInputElementDescs;
                const bool known_position = inputs && desc->InputLayout.NumElements &&
                    _stricmp(inputs[0].SemanticName, "POSITION") == 0 && inputs[0].SemanticIndex == 0 &&
                    inputs[0].InputSlot == 0 && inputs[0].Format == DXGI_FORMAT_R32G32B32_FLOAT &&
                    inputs[0].InputSlotClass == D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA &&
                    (inputs[0].AlignedByteOffset == 0 || inputs[0].AlignedByteOffset == D3D12_APPEND_ALIGNED_ELEMENT);
                if (!known_position) {
                    log("fallback reason=unverified_position_layout\n");
                    pipeline->Release();
                    return status;
                }
            }
            const bool record_layout = (pass == mhwi::EquipmentDrawPass::depth && desc->NumRenderTargets == 0) ||
                (pass == mhwi::EquipmentDrawPass::color && desc->NumRenderTargets == 6) ||
                (pass == mhwi::EquipmentDrawPass::forward && desc->NumRenderTargets == 3);
            DrawPipeline info{pass, family, record_layout};
            if (desc->pRootSignature && desc->pRootSignature == startup_root) info.model_parameter = 21;
            else info.model_parameter = metadata<UINT>(desc->pRootSignature, model_root_tag).value_or(UINT_MAX);
            pipeline->SetPrivateData(pipeline_tag, sizeof(info), &info);
            pipeline->Release();
        }
    }
    return status;
}

HRESULT STDMETHODCALLTYPE create_root(ID3D12Device* device, UINT node, const void* data, SIZE_T length,
                                       REFIID iid, void** result) {
    const auto status = CreateRoot::original(device)(device, node, data, length, iid, result);
    if (SUCCEEDED(status) && result && *result) {
        Root* root = nullptr;
        if (SUCCEEDED(static_cast<IUnknown*>(*result)->QueryInterface(IID_PPV_ARGS(&root)))) {
            const auto slot = mhwi::vertex_b1_parameter(data, length);
            if (const auto b3 = mhwi::vertex_cbv_parameter(data, length, 3))
                root->SetPrivateData(model_root_tag, sizeof(*b3), &*b3);
            if (slot) {
                const auto tagged = root->SetPrivateData(root_tag, sizeof(*slot), &*slot);
                log("root=%p b1_slot=%u tagged=0x%08lx\n", static_cast<void*>(root), *slot,
                    static_cast<unsigned long>(tagged));
            }
            root->Release();
        }
    }
    return status;
}

HRESULT STDMETHODCALLTYPE create_list(ID3D12Device* device, UINT node, D3D12_COMMAND_LIST_TYPE type,
                                      ID3D12CommandAllocator* allocator, Pipeline* pipeline,
                                      REFIID iid, void** result) {
    const auto status = CreateList::original(device)(device, node, type, allocator, pipeline, iid, result);
    if (SUCCEEDED(status) && result && *result && (type == D3D12_COMMAND_LIST_TYPE_DIRECT
        || type == D3D12_COMMAND_LIST_TYPE_COPY || type == D3D12_COMMAND_LIST_TYPE_COMPUTE
    )) {
        List* list = nullptr;
        const auto query=static_cast<IUnknown*>(*result)->QueryInterface(IID_PPV_ARGS(&list));
#ifdef MHWI_RENDER_CANDIDATE
        if(FAILED(query)){
            startup::diagnostic("candidate list_interface type=%u hr=0x%08lx\n",unsigned(type),static_cast<unsigned long>(query));
            if(!startup::complete)startup::check("list_interface",false);
            route::stop("unobserved_list_interface");
        }
#endif
        if (SUCCEEDED(query)) {
            reset_state(list, pipeline);
            const bool mesh_hooks = Release::install(list, release_list) && Reset::install(list, reset) &&
                CopyBuffer::install(list, copy_buffer) && CopyResource::install(list, copy_resource);
            if (type != D3D12_COMMAND_LIST_TYPE_DIRECT || !mesh_hooks || !SetVertices::install(list, set_vertices)) {
#ifdef MHWI_RENDER_CANDIDATE
                if(type==D3D12_COMMAND_LIST_TYPE_DIRECT || !mesh_hooks)route::stop("incomplete_list_observers");
#endif
                list->Release();
                return status;
            }
            const bool installed = Release::install(list, release_list) && Reset::install(list, reset) && Clear::install(list, clear) &&
                SetPipeline::install(list, set_pipeline) && SetRoot::install(list, set_root) &&
                SetCbv::install(list, set_cbv) && SetIndex::install(list, set_index) &&
                SetTargets::install(list, set_targets) && SetPredicate::install(list, set_predicate) &&
                Bundle::install(list, execute_bundle) &&
                Indirect::install(list, execute_indirect) &&
#ifdef MHWI_RENDER_CANDIDATE
                route::Close::install(list,route::closeList) && Draw::install(list,route::actual);
#else
                Draw::install(list, draw);
#endif
#ifdef MHWI_RENDER_CANDIDATE
            if(!installed)route::stop("incomplete_direct_recording_observers");
#endif
            log("direct list=%p hooks=%d same_interface=%d\n", static_cast<void*>(list),
                installed, static_cast<void*>(list) == *result);
            list->Release();
        }
    }
    return status;
}

template<class T>
bool read_value(std::uintptr_t address, T& value) {
    SIZE_T size;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), &value,
                             sizeof(value), &size) && size == sizeof(value);
}

void find_model_constants(std::uintptr_t executable, std::uintptr_t wrapper, ID3D12Device* device) {
    // The verified CreateCommittedResource site stores the upload ring here.
    constexpr unsigned char site[] = {0x48, 0x8d, 0x9f, 0x58, 0x10, 0, 0};
    unsigned char actual[sizeof(site)];
    ID3D12Resource* ring{};
    if (!read_value(executable + 0x23a6b83, actual) || std::memcmp(actual, site, sizeof(site)) ||
        !read_value(wrapper + 0x1058, ring) || !ring) return;
    ComPtr<ID3D12Device> owner;
    const auto desc = ring->GetDesc();
    if (FAILED(ring->GetDevice(IID_PPV_ARGS(&owner))) || owner.Get() != device ||
        desc.Dimension != D3D12_RESOURCE_DIMENSION_BUFFER || desc.Width < 192) return;
    void* mapped{};
    const auto base = ring->GetGPUVirtualAddress();
    D3D12_GPU_VIRTUAL_ADDRESS draw_base{};
    if (!base || !read_value(wrapper + 0x1080, draw_base) || base != draw_base ||
        FAILED(ring->Map(0, nullptr, &mapped))) return;
    model_constants = ring;
    model_constants_base = base;
    model_constants_size = desc.Width;
    model_constants_bytes = static_cast<const unsigned char*>(mapped);
}

void tag_startup_root(std::uintptr_t executable, std::uintptr_t wrapper, ID3D12Device* device) {
    // The worker gates this cached layout on the exact game EXE hash. In the earlier
    // stack capture the first startup signature is returned into wrapper + 0x278.
    constexpr unsigned char creation_site[] = {
        0x48, 0x8b, 0x8f, 0x70, 0x02, 0x00, 0x00, 0x4c, 0x8d, 0x87, 0x78, 0x02, 0x00, 0x00
    };
    unsigned char actual[sizeof(creation_site)];
    Root* root = nullptr;
    if (!read_value(executable + 0x23a6911, actual) || memcmp(actual, creation_site, sizeof(actual)) ||
        !read_value(wrapper + 0x278, root) || !root) {
        log("startup root unavailable or creation site changed\n");
        return;
    }
    Microsoft::WRL::ComPtr<ID3D12Device> owner;
    if (FAILED(root->GetDevice(IID_PPV_ARGS(&owner))) || owner.Get() != device) {
        log("startup root device mismatch\n");
        return;
    }
    constexpr UINT sampled_b1_slot = 19;
    const auto status = root->SetPrivateData(root_tag, sizeof(sampled_b1_slot), &sampled_b1_slot);
    if (SUCCEEDED(status)) startup_root = root;
    log("startup root=%p b1_slot=%u tagged=0x%08lx source=stack-frame15399\n", static_cast<void*>(root),
        sampled_b1_slot, static_cast<unsigned long>(status));
}

bool known_executable(const std::filesystem::path& path) {
    constexpr unsigned char expected[] = {
        0xc2,0xeb,0xbb,0xd2,0xc4,0x9f,0x21,0x6d,0x48,0x4e,0x31,0xa5,0x21,0x9b,0xed,0x41,
        0x9e,0xb1,0xe5,0xe7,0xd2,0x06,0xd0,0x2c,0xba,0x04,0x0a,0x3a,0xb7,0x9d,0x90,0xea
    };
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
#ifdef MHWI_RENDER_CANDIDATE
        startup::win32("CreateFileW.exe",GetLastError());
#endif
        return false;
    }
    LARGE_INTEGER size;
    const bool got_size=GetFileSizeEx(file,&size)!=FALSE;
#ifdef MHWI_RENDER_CANDIDATE
    if(!got_size)startup::win32("GetFileSizeEx",GetLastError());
#endif
    const bool sized = got_size && size.QuadPart > 0 && size.QuadPart <= ULONG_MAX;
    const HANDLE mapping = sized ? CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
#ifdef MHWI_RENDER_CANDIDATE
    if(sized && !mapping)startup::win32("CreateFileMappingW",GetLastError());
#endif
    CloseHandle(file);
    if (!mapping) return false;
    void* bytes = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
#ifdef MHWI_RENDER_CANDIDATE
    if(!bytes)startup::win32("MapViewOfFile",GetLastError());
#endif
    CloseHandle(mapping);
    if (!bytes) return false;
    unsigned char digest[sizeof(expected)];
    const auto result = BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, static_cast<PUCHAR>(bytes),
                                    static_cast<ULONG>(size.QuadPart), digest, sizeof(digest));
#ifdef MHWI_RENDER_CANDIDATE
    if(result<0)startup::diagnostic("candidate startup BCryptHash ntstatus=0x%08lx\n",static_cast<unsigned long>(result));
#endif
    UnmapViewOfFile(bytes);
    return result >= 0 && !std::memcmp(digest, expected, sizeof(expected));
}

#include "equipment_files.inc"

#include "equipment_startup.inc"
#ifdef MHWI_RENDER_CANDIDATE
#include "candidate/route.inc"
#endif

bool startupList(ID3D12Device* device,D3D12_COMMAND_LIST_TYPE type,bool installed,
                 ComPtr<ID3D12CommandAllocator>& allocator,ComPtr<List>& list){
    const bool copy=type==D3D12_COMMAND_LIST_TYPE_COPY;
    const auto allocStep=copy?"copy_allocator":"direct_allocator";
    const auto listStep=copy?"copy_list":"direct_list";
    const auto closeStep=copy?"copy_list_close":"direct_list_close";
    const bool allocated=installed?startup::hr(allocStep,device->CreateCommandAllocator(type,IID_PPV_ARGS(&allocator)))
                                  :startup::skipped(allocStep);
    const bool created=allocated?startup::hr(listStep,device->CreateCommandList(0,type,allocator.Get(),nullptr,IID_PPV_ARGS(&list)))
                                :startup::skipped(listStep);
    if(!created || !list)return startup::skipped(closeStep);
    const bool closed=startup::hr(closeStep,list->Close());
#ifdef MHWI_RENDER_CANDIDATE
    return closed;
#else
    return !copy || closed;
#endif
}

#ifdef MHWI_RENDER_CANDIDATE
struct QueueObservers {
    ID3D12Device* device;
    Queue* swap;
    ComPtr<Queue> queues[2];
    HRESULT create(bool copy){
        D3D12_COMMAND_QUEUE_DESC desc{};
        desc.Type=copy?D3D12_COMMAND_LIST_TYPE_COPY:D3D12_COMMAND_LIST_TYPE_DIRECT;
        return device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queues[copy]));
    }
    bool observe(bool copy){return Submit::install(queues[copy].Get(),route::execute);}
    bool observeSwapchain(){return Submit::install(swap,route::execute);}
    bool install(){return CreateQueue::install(device,create_queue);}
};

template<class QueueOps,class Sites,class Load>
DWORD initializeDevice(const ComPtr<ID3D12Device>& device,IDXGISwapChain* chain,const ComPtr<Queue>& swapchain_queue,
                       uintptr_t executable,Sites& io,Load load){
#else
DWORD initializeDevice(const ComPtr<ID3D12Device>& device,IDXGISwapChain* chain,const ComPtr<Queue>& swapchain_queue){
#endif
    // The game can create its body depth and color pipelines while shape files are loading.
    const bool pipelines = startup::check("pipeline_hook",CreatePipeline::install(device.Get(), create_pipeline));
#ifdef MHWI_RENDER_CANDIDATE
    load();
#else
    load_equipment_files(plugin);
#endif
    equipment_reader_ready.store(true);
    startup::check("equipment_reader",true);
    const bool mesh_resources_hooked = startup::check("committed_resource_hook",CreateCommitted::install(device.Get(), create_committed));
#ifdef MHWI_RENDER_CANDIDATE
    const bool weight_buffer=startup::check("weight_data",!installed_equipment.previews.empty());
#else
    auto activeSubmit=submit;
    const bool weight_buffer = !installed_equipment.previews.empty() && startup_root && initialize_weights(device.Get());
#endif
    const bool roots = startup::check("root_hook",CreateRoot::install(device.Get(), create_root));
    const bool installed = startup::check("create_list_hook",CreateList::install(device.Get(), create_list));
    // Native COPY lists use a different method table from DIRECT lists.
    // Exercise the existing creation callback before the game's mesh uploads.
    bool copy_list_ready = false;
    {
        ComPtr<ID3D12CommandAllocator> copy_allocator;
        ComPtr<List> copy_list;
        copy_list_ready=startupList(device.Get(),D3D12_COMMAND_LIST_TYPE_COPY,installed,copy_allocator,copy_list);
    }
    log("startup copy_list_ready=%d\n",copy_list_ready);
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> list;
    const bool controlList=startupList(device.Get(),D3D12_COMMAND_LIST_TYPE_DIRECT,installed,allocator,list);
    log("metadata pipeline_hook=%d root_hook=%d control_list=%d weights_ready=%d\n",
        pipelines, roots, controlList, weight_buffer);
    {
        std::lock_guard lock(state_mutex);
        observed_chain = chain;
    }
    const bool present_hook = startup::check("present_hook",Present::install(chain, present));
#ifdef MHWI_RENDER_CANDIDATE
    startup::check("control_list",controlList);
    QueueOps observers{device.Get(),swapchain_queue.Get()};
    const bool sources=route::installSources(observers,present_hook,swapchain_queue!=nullptr,controlList,
        [&]{return route::install(executable,io);});
    return sources && weight_buffer && pipelines && roots && mesh_resources_hooked && copy_list_ready ? 0 : 3;
#else
    ComPtr<Queue> control_queue;
    D3D12_COMMAND_QUEUE_DESC desc{};
    const bool submit_hook = present_hook &&
        SUCCEEDED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&control_queue))) &&
        Submit::install(control_queue.Get(), activeSubmit) &&
        (!swapchain_queue || Submit::install(swapchain_queue.Get(), activeSubmit));
    ComPtr<Queue> copy_queue;
    D3D12_COMMAND_QUEUE_DESC copy_desc{};
    copy_desc.Type = D3D12_COMMAND_LIST_TYPE_COPY;
    const bool copy_hook = SUCCEEDED(device->CreateCommandQueue(&copy_desc, IID_PPV_ARGS(&copy_queue))) &&
        Submit::install(copy_queue.Get(), activeSubmit);
    {
        std::lock_guard lock(state_mutex);
        can_submit_weights = submit_hook && weight_buffer && pipelines && roots && list
            && copy_hook && mesh_resources_hooked
            && copy_list_ready;
        runtime_ready.store(can_submit_weights);
    }
    log("frame present_hook=%d submit_hook=%d\n", present_hook, submit_hook);
    return list ? 0 : 3;
#endif
}

DWORD observe_renderer() {
    if (!startup::check("executable_hash",known_executable(module_file(nullptr)))) {
        log("fallback reason=unverified_executable\n");
        return 1;
    }

    const auto executable = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto update = executable + 0x23931e0;
    constexpr unsigned char expected[] = {0x48, 0x83, 0xec, 0x28, 0x48, 0x8b, 0x05};
#ifndef MHWI_RENDER_CANDIDATE
    unsigned char prologue[sizeof(expected)];
#endif
    std::int32_t displacement;
#ifdef MHWI_RENDER_CANDIDATE
    route::game=executable;
    route::GameSites io;
    if(!io.matches("renderer_signature",0x23931e0,reinterpret_cast<const char*>(expected),sizeof(expected)))return 1;
    SIZE_T count{};
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(update+7),&displacement,sizeof(displacement),&count)){
        startup::win32("ReadProcessMemory.renderer_displacement",GetLastError());
        startup::check("renderer_displacement",false);return 1;
    }
    if(!startup::check("renderer_displacement",count==sizeof(displacement)))return 1;
#else
    if (!read_value(update, prologue) || memcmp(prologue, expected, sizeof(expected)) ||
        !read_value(update + 7, displacement)) {
        log("swapchain renderer signature mismatch\n");
        return 1;
    }
#endif
    const auto global = update + 11 + displacement;
    bool waiting_for_constants = false;
    for (unsigned attempt = 0; attempt < 300; ++attempt, Sleep(100)) {
        std::uintptr_t renderer, wrapper;
        IDXGISwapChain* chain = nullptr;
        if (!read_value(global, renderer) || !renderer ||
            !read_value(renderer + 0x78, wrapper) || !wrapper ||
            !read_value(wrapper + 0x1470, chain) || !chain) continue;
        ComPtr<ID3D12Device> device;
        ComPtr<Queue> swapchain_queue;
        HRESULT status = chain->GetDevice(IID_PPV_ARGS(&swapchain_queue));
#ifdef MHWI_RENDER_CANDIDATE
        startup::diagnostic("candidate startup optional_swapchain_queue hr=0x%08lx\n",static_cast<unsigned long>(status));
#endif
        if (SUCCEEDED(status)) status = swapchain_queue->GetDevice(IID_PPV_ARGS(&device));
        else status = chain->GetDevice(IID_PPV_ARGS(&device));
        log("swapchain get_device hr=0x%08lx object=%d queue=%p\n", static_cast<unsigned long>(status),
            device != nullptr, static_cast<void*>(swapchain_queue.Get()));
        if (!startup::check("swapchain_device",device!=nullptr)) return 2;

#ifndef MHWI_RENDER_CANDIDATE
        find_model_constants(executable, wrapper, device.Get());
        if (!model_constants_bytes) {
            if (!waiting_for_constants) log("waiting for mapped CBModel ring\n");
            waiting_for_constants = true;
            continue;
        }
        log("CBModel ring size=%llu\n", model_constants_size);
        tag_startup_root(executable, wrapper, device.Get());
#endif
#ifdef MHWI_RENDER_CANDIDATE
        return initializeDevice<QueueObservers>(device,chain,swapchain_queue,executable,io,[]{load_equipment_files(plugin);});
#else
        return initializeDevice(device,chain,swapchain_queue);
#endif
    }
    if (waiting_for_constants) {
        log("mapped CBModel ring unavailable after startup timeout\n");
        return 4;
    }
    startup::check("swapchain_timeout",false);
    log("swapchain not observed in 30 seconds\n");
    return 4;
}
DWORD WINAPI observe_existing_device(void*) {
    wchar_t log_path[MAX_PATH];
    const auto length = GetEnvironmentVariableW(L"MHWI_OBSERVER_LOG", log_path, ARRAYSIZE(log_path));
    if (length && length < ARRAYSIZE(log_path)) {
        output = CreateFileW(log_path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    log("probe pid=%lu stage=%u\n", GetCurrentProcessId(), 3u);
#ifdef MHWI_RENDER_CANDIDATE
    return route::runStartup([]{
        HMODULE pinned{};
        if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&observe_existing_device),&pinned))return true;
        startup::win32("GetModuleHandleExW",GetLastError());return false;
    },[]{return observe_renderer()==0;},[]{return route::startValidation();});
#else
    return observe_renderer();
#endif
}

}

#include "equipment_api.inc"

#ifdef MHWI_RENDER_CANDIDATE
#include "candidate/reservation_report.inc"
extern "C" void mhwi_attempt_result(const char* attempt,void* target,const safetyhook::InlineHook::Error* error) noexcept {
    if(!error)startup::diagnostic("candidate hook attempt=%s target=%p result=ok\n",attempt,target);
    else if(error->type==safetyhook::InlineHook::Error::BAD_ALLOCATION)
        startup::diagnostic("candidate hook attempt=%s target=%p inline=%u allocator=%u\n",
            attempt,target,unsigned(error->type),unsigned(error->allocator_error));
    else startup::diagnostic("candidate hook attempt=%s target=%p inline=%u ip=%p\n",
        attempt,target,unsigned(error->type),static_cast<void*>(error->ip));
}
#endif

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID process_exit) {
    if (reason == DLL_PROCESS_DETACH && process_exit) {
        // The process is ending. Do not call hooked Release from CRT destruction.
        for (auto& control : controls) control.list.Detach();
    }
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    plugin = module;
    HANDLE worker = CreateThread(nullptr, 0, observe_existing_device, nullptr, 0, nullptr);
#ifdef MHWI_RENDER_CANDIDATE
    if(!worker){
        startup::win32("CreateThread.startup",GetLastError());
        startup::check("startup_thread",false);
        route::startupStatus("startup_terminal");
        return FALSE;
    }
#endif
    if (worker) CloseHandle(worker);
    return TRUE;
}
