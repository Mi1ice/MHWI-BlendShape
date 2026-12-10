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
#include "model_bone_range.h"
#include "mesh_upload.h"
#include "equipped_slot.h"
#define MHWI_BLEND_SHAPE_EXPORTS
#include <string_view>
#include "../include/equipment_api.h"
#include "equipment_preview.h"
#include "observer_log.h"

namespace {
std::atomic<bool> runtime_ready{false};

HMODULE plugin = nullptr;
std::mutex hooks_mutex;
std::mutex state_mutex;
std::mutex submission_mutex;
bool saw_draw = false;

bool replace(void** slot, void* next) {
    DWORD protection;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection)) return false;
    InterlockedExchangePointer(slot, next);
    VirtualProtect(slot, sizeof(*slot), protection, &protection);
    return true;
}

template<unsigned Index, class Result, class Object, class... Args>
struct Method {
    using Function = Result (STDMETHODCALLTYPE*)(Object*, Args...);
    inline static std::unordered_map<void**, Function> originals;

    static void** table(Object* object) { return *reinterpret_cast<void***>(object); }

    static bool install(Object* object, Function hook) try {
        std::lock_guard lock(hooks_mutex);
        auto* slots = table(object);
        auto entry = originals.try_emplace(slots, reinterpret_cast<Function>(slots[Index]));
        if (!entry.second) return true;
        if (replace(&slots[Index], reinterpret_cast<void*>(hook))) return true;
        originals.erase(entry.first);
        return false;
    } catch (const std::bad_alloc&) {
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
    bool require_verified_root{};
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
    uint64_t override_epoch{};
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
ComPtr<IUnknown> startup_depth_identity;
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
#include "weight_override.inc"
std::atomic<bool> equipment_reader_ready{false};
void refresh_equipment(); // Caller holds state_mutex.

bool observe_mesh_evidence(DrawTarget target, const SampledRecord& record,
                           const std::array<mhwi::MeshBinding, 2>& mesh, UINT64 constants) {
    auto& state = weight_override;
    if (state.target != target || GetTickCount64() > state.watch_until) return false;
    const auto& slot = equipment_catalogue(target.first);
    if (slot.generation != record.wear || !draw_belongs_to(constants, slot.snapshot.owner)) return false;

    auto read = [](uintptr_t address, auto& value) { return read_value(address, value); };
    const auto range = mhwi::equipment::read_model_bone_range(read, slot.snapshot.model);
    auto& proof = state.proof;
    if (proof.content.id && proof.wear == record.wear && proof.revision == record.revision &&
        proof.bones == range && proof.matches(mesh)) {
        proof.seen = frame;
        return true;
    }

    state.invalidate();
    const auto stream = mesh[0].stream.lock();
    const auto image = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto live = mhwi::equipment::read_equipped_slot(read, image, target.first);
    uintptr_t wrapper{}, backing{}, type{}, gpu{};
    using namespace mhwi::equipment;
    std::array<uint8_t, model_bone_mapping_bytes> mapping{};
    std::array<uint8_t, 255 * model_bone_record_bytes> bones{};
    const auto bone_bytes = range.count * model_bone_record_bytes;
    SIZE_T copied{};
    if (!stream || !range.count || !(live == slot.snapshot) ||
        !read(live.source, wrapper) || wrapper != image + 0x354d158 || !read(live.source + 0x60, backing) ||
        !read(backing, type) || type != image + 0x3539948 || !read(backing + 0x40, gpu) || gpu != stream->address ||
        !ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(range.records), bones.data(),
                           bone_bytes, &copied) || copied != bone_bytes ||
        !read(live.model + 0x1f0, mapping) ||
        std::any_of(mapping.begin(), mapping.end(), [&](uint8_t index) { return index != 255 && index >= range.count; }) ||
        !(range == read_model_bone_range(read, live.model)) ||
        !(live == read_equipped_slot(read, image, target.first))) return false;

    const auto& bytes = stream->record_vertices.at(record.preview->record_draw);
    if (bytes.empty() || bytes.size() > UINT32_MAX) return false;
    MHWI_MeshEvidence content{};
    content.record = record.preview->data.geometry.record;
    content.vertex_bytes = static_cast<uint32_t>(bytes.size());
    content.bone_bytes = bone_bytes;
    content.mapping_bytes = static_cast<uint32_t>(mapping.size());
    const auto hash = [](const uint8_t* data, uint32_t count, uint8_t (&digest)[32]) {
        return BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<uint8_t*>(data), count, digest, sizeof(digest)) >= 0;
    };
    if (!hash(bytes.data(), content.vertex_bytes, content.vertices) ||
        !hash(bones.data(), content.bone_bytes, content.bones) ||
        !hash(mapping.data(), content.mapping_bytes, content.mapping)) return false;
    content.id = ++state.next_evidence;
    proof = {content, record.wear, record.revision, frame, range, mesh};
    return true;
}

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
                pair->revision != record.revision || pair->override_epoch != record.override_epoch ||
                pair->vertex_source.stream.lock() != vertices ||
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
    pair->override_epoch = record.override_epoch;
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
    bool incomplete_candidates = false;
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

void reset_state(List* list, Pipeline* pipeline) {
    std::lock_guard lock(state_mutex);
    auto& state = lists[list];
    const auto queue = state.last_queue;
    state = {};
    state.last_queue = queue;
    state.recording = ++recordings;
    state.pipeline = pipeline;
    state.has_reset = true;
    state.b1.reset();
}

HRESULT STDMETHODCALLTYPE reset(List* list, ID3D12CommandAllocator* allocator, Pipeline* pipeline) {
    const auto result = Reset::original(list)(list, allocator, pipeline);
    if (SUCCEEDED(result)) reset_state(list, pipeline);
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
    const bool incomplete = state.incomplete_candidates;
    auto candidates = std::move(state.candidates);
    auto mesh_uploads = std::move(state.mesh_uploads);
    const auto recording = state.recording;
    const auto queue = state.last_queue;
    state = {};
    state.recording = recording;
    state.last_queue = queue;
    state.incomplete_candidates = incomplete;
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

std::optional<UINT> model_parameter(Root* root, bool recover_early_depth) {
    if (!root) return {};
    if (root == startup_root) return 21;
    const auto observed = metadata<UINT>(root, model_root_tag);
    if (observed || !recover_early_depth || !startup_depth_identity) return observed;
    ComPtr<IUnknown> actual;
    if (SUCCEEDED(root->QueryInterface(IID_PPV_ARGS(&actual))) && actual.Get() == startup_depth_identity.Get())
        return 12;
    return {};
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
    state.model_parameter = model_parameter(root, true);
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
    const bool incomplete = state.incomplete_candidates;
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
    state.incomplete_candidates = incomplete;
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
        // Only tracked recordings can supply proof for an instrumented draw.
        const auto entry = lists.find(list);
        if (entry != lists.end()) try {
            auto& state = entry->second;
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
                if (observer_output.load() != INVALID_HANDLE_VALUE && frame % 120 == 0)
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
                    // New slot-12 pairs require proof from both the PSO and the currently bound root.
                    // Legacy depth shaders retain their fallback for roots created before observation.
                    const bool owner_layout = pipeline->require_verified_root
                        ? pipeline->model_parameter == owner_slot && state.model_parameter == owner_slot
                        : state.model_parameter.value_or(pipeline->model_parameter) == owner_slot ||
                          (!state.model_parameter && pipeline->model_parameter == UINT_MAX && (slot5_depth || leg_depth));
                    if (owner_layout && pipeline->record_layout &&
                        observe_mesh_evidence(record_target, *record, record_bindings, std::get<2>(key)) &&
                        weight_override.sampled && weight_override.sampled->override_epoch == weight_override.epoch &&
                        weight_override.active(frame, GetTickCount64()))
                        record = &*weight_override.sampled;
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
        } catch (const std::bad_alloc&) {
            entry->second.incomplete_candidates = true;
            deformed_vertex = {};
            log_author("draw preparation", "current wear", "allocation unavailable");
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

bool lost_observations = false; // Protected by state_mutex.
void STDMETHODCALLTYPE submit(Queue* queue, UINT count, ID3D12CommandList* const* command_lists) {
    const auto next = Submit::original(queue);
    static thread_local bool forwarding = false;
    if (forwarding) {
        next(queue, count, command_lists);
        return;
    }
    std::unique_lock lock(state_mutex);
    bool tracked = false;
    for (UINT i = 0; i < count; ++i) {
        const auto it = lists.find(command_lists[i]);
        if (it == lists.end()) continue;
        it->second.last_queue = queue;
        tracked |= !it->second.candidates.empty() || !it->second.mesh_uploads.empty() || it->second.incomplete_candidates;
    }
    lock.unlock();
    if (!tracked) {
        next(queue, count, command_lists);
        return;
    }
    std::lock_guard submit_lock(submission_mutex);
    lock.lock();
    using PairPositions = std::pair<std::size_t, std::size_t>;
    std::vector<Candidate> batch;
    std::vector<mhwi::MeshUpload> uploads;
    std::optional<std::unordered_map<mhwi::VerifiedMeshStream*, bool>> matching_uploads;
    std::vector<PairPositions> pairs;
    std::array<PairPositions, pair_capacity> selected{};
    std::array<std::shared_ptr<const unsigned>, pair_capacity> fallback_leases{};
    EnabledSlots enabled{};
    unsigned eligible = 0, selected_count = 0;
    bool references = false, incomplete = false;
    // Only this preparation region may abandon a batch. No GPU command has been submitted yet.
    try {
        for (UINT i = 0; i < count; ++i) {
            const auto it = lists.find(command_lists[i]);
            if (it == lists.end()) continue;
            const auto& state = it->second;
            incomplete |= state.incomplete_candidates;
            batch.insert(batch.end(),state.candidates.begin(),state.candidates.end());
            uploads.insert(uploads.end(),state.mesh_uploads.begin(),state.mesh_uploads.end());
        }
        if (!uploads.empty()) matching_uploads.emplace();
        for (const auto& copy : uploads) {
            copy.proof->completion.Reset();
            ++copy.proof->generation;
            (*matching_uploads)[copy.proof.get()] = mhwi::verify_record_copy(copy);
        }

        references = std::any_of(batch.begin(), batch.end(), [](const auto& c) { return !!c.weight; });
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
            if (weight->override_epoch && (weight->override_epoch != weight_override.epoch ||
                !weight_override.active(frame, GetTickCount64()) ||
                !same_bone_range(equipment_catalogue(weight->part).snapshot.model) ||
                !weight_override.proof.matches(batch[i].mesh) ||
                !weight_override.proof.matches(batch[color].mesh))) continue;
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
        selected_count = !incomplete && eligible <= pair_capacity ? eligible : 0;
        TargetSet available, ambiguous;
        for (unsigned i = 0; i < selected_count; ++i) {
            const auto& weight = batch[selected[i].first].weight;
            if (!available.insert(weight->target).second) ambiguous.insert(weight->target);
        }
        ambiguous_targets.insert(ambiguous.begin(), ambiguous.end());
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
    } catch (const std::bad_alloc&) {
        // Every instrumented draw has an initialized gate, and clears that gate
        // after its two branches. Without an enabling prologue it executes native.
        // Pin every recorded slot until the real submission gets a retirement fence.
        for (UINT i = 0; i < count; ++i) {
            const auto it = lists.find(command_lists[i]);
            if (it == lists.end()) continue;
            for (const auto& c : it->second.candidates) {
                if (!c.weight) continue;
                const auto& lease = c.weight->slot;
                fallback_leases[*lease] = lease;
                references = true;
                const auto found = pending.find(c.key);
                if (found != pending.end() && found->second.lock() == c.weight) pending.erase(found);
            }
            for (const auto& copy : it->second.mesh_uploads) {
                copy.proof->completion.Reset();
                ++copy.proof->generation;
            }
        }
        matching_uploads.reset();
        pairs.clear();
        batch.clear();
        enabled = {};
        selected_count = 0;
        lost_observations = true;
        observed_targets.clear();
        log_author("submit preparation","current batch","allocation unavailable");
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
    if (matching_uploads && std::any_of(matching_uploads->begin(), matching_uploads->end(), [](const auto& item) { return item.second; })) {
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
    // Observation is optional; fence retirement below must still run after submitting real work.
    try {
        if (control && signaled && !lost_observations) for (unsigned i = 0; i < selected_count; ++i) {
            const auto& c = batch[selected[i].first];
            const auto& w = *c.weight;
            if (w.sampled_frame == frame &&
                !observed_targets.emplace(w.target, ObservedTarget{w.generation, c.mesh}).second)
                ambiguous_targets.insert(w.target);
        }
    } catch (const std::bad_alloc&) {
        lost_observations = true;
        observed_targets.clear();
    }
    if (upload_done) {
        for (auto [proof, matches] : *matching_uploads) {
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
        for (const auto& lease : fallback_leases)
            if (lease) shape_slots.submitted(*lease, retire);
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
    const auto manual = weight_override.target ? frame_records.find(*weight_override.target) : frame_records.end();
    weight_override.sample(manual == frame_records.end() ? nullptr : &manual->second, frame, GetTickCount64());
    observed_targets.clear();
    ambiguous_targets.clear();
    pending.clear();
}

HRESULT STDMETHODCALLTYPE present(IDXGISwapChain* chain, UINT interval, UINT flags) {
    if (chain == observed_chain && !(flags & DXGI_PRESENT_TEST)) {
        std::lock_guard submit_lock(submission_mutex);
        std::lock_guard lock(state_mutex);
        ++frame;
        lost_observations = false;
        refresh_equipment();
        try {
            sample_verified_draws();
        } catch (const std::bad_alloc&) {
            frame_records.clear();
            weight_override.invalidate();
            observed_targets.clear();
            ambiguous_targets.clear();
            pending.clear();
            log_author("frame sample", "current wear", "allocation unavailable");
        }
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
            auto family = mhwi::ShaderFamily::standard;
            bool require_verified_root{};
            const auto pass = mhwi::classify_equipment_pipeline(*desc, family, &require_verified_root);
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
            info.require_verified_root = require_verified_root;
            info.model_parameter = model_parameter(desc->pRootSignature,
                require_verified_root && pass == mhwi::EquipmentDrawPass::depth).value_or(UINT_MAX);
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

// Both flags are protected by state_mutex. A late failure can race startup publication.
bool required_hook_failed = false;
bool hook_startup_finished = false;

bool required_hook(bool installed, const char* object, const char* method) {
    if (!installed) {
        std::lock_guard lock(state_mutex);
        if (!required_hook_failed) {
            required_hook_failed = true;
            can_submit_weights = false;
            runtime_ready.store(false);
            log("fallback reason=required_hook stage=%s object=%s method=%s\n",
                hook_startup_finished ? "runtime" : "startup", object, method);
        }
    }
    return installed;
}

bool finish_hook_startup(bool prerequisites) {
    std::lock_guard lock(state_mutex);
    hook_startup_finished = true;
    can_submit_weights = prerequisites && !required_hook_failed;
    runtime_ready.store(can_submit_weights);
    return can_submit_weights;
}

const char* list_type_name(D3D12_COMMAND_LIST_TYPE type) {
    if (type == D3D12_COMMAND_LIST_TYPE_DIRECT) return "DIRECT";
    return type == D3D12_COMMAND_LIST_TYPE_COPY ? "COPY" : "COMPUTE";
}

void observe_created_list(List* list, D3D12_COMMAND_LIST_TYPE type, Pipeline* pipeline, bool same_interface) {
    const char* object = list_type_name(type);
    if (!required_hook(Release::install(list, release_list), object, "Release")) return;
    try {
        reset_state(list, pipeline);
    } catch (const std::bad_alloc&) {
        required_hook(false, object, "recording state");
        return;
    }
    if (!required_hook(Reset::install(list, reset), object, "Reset") ||
        !required_hook(CopyBuffer::install(list, copy_buffer), object, "CopyBufferRegion") ||
        !required_hook(CopyResource::install(list, copy_resource), object, "CopyResource") ||
        type != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    const bool installed =
        required_hook(SetVertices::install(list, set_vertices), object, "IASetVertexBuffers") &&
        required_hook(Clear::install(list, clear), object, "ClearState") &&
        required_hook(SetPipeline::install(list, set_pipeline), object, "SetPipelineState") &&
        required_hook(SetRoot::install(list, set_root), object, "SetGraphicsRootSignature") &&
        required_hook(SetCbv::install(list, set_cbv), object, "SetGraphicsRootConstantBufferView") &&
        required_hook(SetIndex::install(list, set_index), object, "IASetIndexBuffer") &&
        required_hook(SetTargets::install(list, set_targets), object, "OMSetRenderTargets") &&
        required_hook(SetPredicate::install(list, set_predicate), object, "SetPredication") &&
        required_hook(Bundle::install(list, execute_bundle), object, "ExecuteBundle") &&
        required_hook(Indirect::install(list, execute_indirect), object, "ExecuteIndirect") &&
        required_hook(Draw::install(list, draw), object, "DrawIndexedInstanced");
    log("direct list=%p hooks=%d same_interface=%d\n", static_cast<void*>(list), installed, same_interface);
}

HRESULT STDMETHODCALLTYPE create_list(ID3D12Device* device, UINT node, D3D12_COMMAND_LIST_TYPE type,
                                      ID3D12CommandAllocator* allocator, Pipeline* pipeline,
                                      REFIID iid, void** result) {
    const auto status = CreateList::original(device)(device, node, type, allocator, pipeline, iid, result);
    if (SUCCEEDED(status) && result && *result && (type == D3D12_COMMAND_LIST_TYPE_DIRECT ||
        type == D3D12_COMMAND_LIST_TYPE_COPY || type == D3D12_COMMAND_LIST_TYPE_COMPUTE)) {
        ComPtr<List> list;
        if (required_hook(SUCCEEDED(static_cast<IUnknown*>(*result)->QueryInterface(IID_PPV_ARGS(&list))),
                          list_type_name(type), "QueryInterface"))
            observe_created_list(list.Get(), type, pipeline, static_cast<void*>(list.Get()) == *result);
    }
    return status;
}

bool probe_list(ID3D12Device* device, D3D12_COMMAND_LIST_TYPE type) {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<List> list;
    if (FAILED(device->CreateCommandAllocator(type, IID_PPV_ARGS(&allocator))) ||
        FAILED(device->CreateCommandList(0, type, allocator.Get(), nullptr, IID_PPV_ARGS(&list))) ||
        !list || FAILED(list->Close())) return false;
    // Verify that the creation callback saw the probe and no required install failed.
    std::lock_guard lock(state_mutex);
    return lists.count(list.Get()) != 0 && !required_hook_failed;
}

bool probe_command_lists(ID3D12Device* device) {
    if (!required_hook(CreateList::install(device, create_list), "device", "CreateCommandList")) return false;
    const bool copy = probe_list(device, D3D12_COMMAND_LIST_TYPE_COPY);
    const bool direct = probe_list(device, D3D12_COMMAND_LIST_TYPE_DIRECT);
    log("startup copy_list_ready=%d direct_list_ready=%d\n", copy, direct);
    return copy && direct;
}

bool hook_submission_queues(ID3D12Device* device, Queue* swapchain_queue, bool present_hook) {
    ComPtr<Queue> control_queue;
    D3D12_COMMAND_QUEUE_DESC desc{};
    const bool submit_hook = present_hook &&
        SUCCEEDED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&control_queue))) &&
        required_hook(Submit::install(control_queue.Get(), submit), "DIRECT queue", "ExecuteCommandLists") &&
        (!swapchain_queue || required_hook(Submit::install(swapchain_queue, submit), "swapchain queue", "ExecuteCommandLists"));
    ComPtr<Queue> copy_queue;
    D3D12_COMMAND_QUEUE_DESC copy_desc{};
    copy_desc.Type = D3D12_COMMAND_LIST_TYPE_COPY;
    const bool copy_hook = SUCCEEDED(device->CreateCommandQueue(&copy_desc, IID_PPV_ARGS(&copy_queue))) &&
        required_hook(Submit::install(copy_queue.Get(), submit), "COPY queue", "ExecuteCommandLists");
    log("frame present_hook=%d submit_hook=%d copy_hook=%d\n", present_hook, submit_hook, copy_hook);
    return submit_hook && copy_hook;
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

// Recreate the full sampled 1.1 depth layout on this device. Its slot proof
// applies only to the same live COM object, even if another root also has VS b3 at 12.
ComPtr<IUnknown> startup_depth_root_identity(ID3D12Device* device) {
    const D3D12_DESCRIPTOR_RANGE1 ranges[] = {
        {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 0, 0, D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND},
        {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 16, 0, 0, D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND}
    };
    D3D12_ROOT_PARAMETER1 parameters[14]{};
    for (UINT i = 0; i < 14; ++i) {
        auto& parameter = parameters[i];
        parameter.ShaderVisibility = i < 7 ? D3D12_SHADER_VISIBILITY_PIXEL : D3D12_SHADER_VISIBILITY_VERTEX;
        const UINT index = i % 7;
        if (index < 2) {
            parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameter.DescriptorTable = {1, &ranges[index]};
        } else {
            parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            parameter.Descriptor = {index - 2, 0, D3D12_ROOT_DESCRIPTOR_FLAG_DATA_STATIC};
        }
    }
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC desc{};
    desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
    desc.Desc_1_1 = {14, parameters, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    ComPtr<ID3DBlob> blob;
    ComPtr<Root> reference;
    ComPtr<IUnknown> identity;
    if (FAILED(D3D12SerializeVersionedRootSignature(&desc, &blob, nullptr)) ||
        mhwi::vertex_cbv_parameter(blob->GetBufferPointer(), blob->GetBufferSize(), 3) != 12u ||
        FAILED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&reference))) ||
        FAILED(reference.As(&identity))) return {};
    return identity;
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
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    const bool sized = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= ULONG_MAX;
    const HANDLE mapping = sized ? CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
    CloseHandle(file);
    if (!mapping) return false;
    void* bytes = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(mapping);
    if (!bytes) return false;
    unsigned char digest[sizeof(expected)];
    const auto result = BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, static_cast<PUCHAR>(bytes),
                                    static_cast<ULONG>(size.QuadPart), digest, sizeof(digest));
    UnmapViewOfFile(bytes);
    return result >= 0 && !std::memcmp(digest, expected, sizeof(expected));
}

#include "equipment_files.inc"

#include "equipment_startup.inc"

DWORD WINAPI observe_existing_device(void*) try {
    wchar_t log_path[MAX_PATH];
    const auto length = GetEnvironmentVariableW(L"MHWI_OBSERVER_LOG", log_path, ARRAYSIZE(log_path));
    if (length && length < ARRAYSIZE(log_path)) {
        observer_output = CreateFileW(log_path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    log("probe pid=%lu stage=%u\n", GetCurrentProcessId(), 3u);
    if (!known_executable(module_file(nullptr))) {
        log("fallback reason=unverified_executable\n");
        return 1;
    }

    const auto executable = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto update = executable + 0x23931e0;
    constexpr unsigned char expected[] = {0x48, 0x83, 0xec, 0x28, 0x48, 0x8b, 0x05};
    unsigned char prologue[sizeof(expected)];
    std::int32_t displacement;
    if (!read_value(update, prologue) || memcmp(prologue, expected, sizeof(expected)) ||
        !read_value(update + 7, displacement)) {
        log("swapchain renderer signature mismatch\n");
        return 1;
    }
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
        if (SUCCEEDED(status)) status = swapchain_queue->GetDevice(IID_PPV_ARGS(&device));
        else status = chain->GetDevice(IID_PPV_ARGS(&device));
        log("swapchain get_device hr=0x%08lx object=%d queue=%p\n", static_cast<unsigned long>(status),
            device != nullptr, static_cast<void*>(swapchain_queue.Get()));
        if (!device) return 2;

        find_model_constants(executable, wrapper, device.Get());
        if (!model_constants_bytes) {
            if (!waiting_for_constants) log("waiting for mapped CBModel ring\n");
            waiting_for_constants = true;
            continue;
        }
        log("CBModel ring size=%llu\n", model_constants_size);
        tag_startup_root(executable, wrapper, device.Get());
        startup_depth_identity = startup_depth_root_identity(device.Get());
        // The game can create its body depth and color pipelines while shape files are loading.
        const bool pipelines = required_hook(CreatePipeline::install(device.Get(), create_pipeline), "device", "CreateGraphicsPipelineState");
        if (!load_equipment_files(plugin)) return 5;
        const bool mesh_resources_hooked = required_hook(CreateCommitted::install(device.Get(), create_committed), "device", "CreateCommittedResource");
        const bool weight_buffer = !installed_equipment.previews.empty() && startup_root && initialize_weights(device.Get());
        const bool roots = required_hook(CreateRoot::install(device.Get(), create_root), "device", "CreateRootSignature");
        const bool lists_ready = probe_command_lists(device.Get());
        log("metadata pipeline_hook=%d root_hook=%d lists_ready=%d weights_ready=%d\n",
            pipelines, roots, lists_ready, weight_buffer);
        {
            std::lock_guard lock(state_mutex);
            observed_chain = chain;
        }
        const bool present_hook = required_hook(Present::install(chain, present), "swapchain", "Present");
        const bool queues_ready = hook_submission_queues(device.Get(), swapchain_queue.Get(), present_hook);
        const bool ready = finish_hook_startup(lists_ready && queues_ready && weight_buffer && pipelines &&
                                              roots && mesh_resources_hooked);
        log("startup runtime_ready=%d\n", ready);
        return ready ? 0 : 3;
    }
    if (waiting_for_constants) {
        log("mapped CBModel ring unavailable after startup timeout\n");
        return 4;
    }
    log("swapchain not observed in 30 seconds\n");
    return 4;
} catch (...) {
    std::lock_guard lock(state_mutex);
    can_submit_weights = false;
    runtime_ready.store(false);
    log_author("observer startup", "catalogue", "initialization failed");
    return 5;
}
}

#include "equipment_api.inc"

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID process_exit) {
    if (reason == DLL_PROCESS_DETACH && process_exit) {
        // The process is ending. Do not call hooked Release from CRT destruction.
        for (auto& control : controls) control.list.Detach();
    }
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    plugin = module;
    HANDLE worker = CreateThread(nullptr, 0, observe_existing_device, nullptr, 0, nullptr);
    if (worker) CloseHandle(worker);
    return TRUE;
}
