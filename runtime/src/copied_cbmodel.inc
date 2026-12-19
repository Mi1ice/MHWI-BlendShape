// Descriptor callbacks never take state_mutex. Readers take state_mutex first.
// Never write descriptors or add GPU waits.
namespace copied {
// A cache collision discards evidence. Both the full handle and its version
// must match at submit time, including after a descriptor copy.
constexpr size_t capacity = 262144;
std::unique_ptr<View[]> shadow;
View& view(UINT64 h) { return shadow[(h>>4)%capacity]; }
View lookup(UINT64 h) {
    std::lock_guard lock(descriptor_mutex);
    return view(h);
}
bool current(const Evidence& t) {
    const auto& v = view(t.handle);
    return t.version && v.handle == t.handle && v.version == t.version;
}
// Hints only. Keep recently resolved draws separate so unrelated CBV creation
// cannot evict them. A missed address must fall back, never read live upload data.
struct Hints {
    std::array<UINT64, 2 * weight_slots> addresses{};
    size_t next{};
    void add(UINT64 address) { addresses[next++ % addresses.size()] = address; }
};
Hints created, resolved; // descriptor_mutex and state_mutex, respectively
void STDMETHODCALLTYPE cbv(Device* dev, const D3D12_CONSTANT_BUFFER_VIEW_DESC* desc, Cpu dst) {
    MakeCbv::original(dev)(dev, desc, dst);
    std::lock_guard lock(descriptor_mutex);
    if (desc && desc->BufferLocation >= draw_base && desc->BufferLocation-draw_base < model_constants_size)
        created.add(desc->BufferLocation);
    view(dst.ptr) = {dst.ptr, desc ? desc->BufferLocation : 0, ++descriptor_id, desc ? desc->SizeInBytes : 0};
}
void invalidate(Cpu dst) {
    std::lock_guard lock(descriptor_mutex);
    if (view(dst.ptr).handle == dst.ptr) view(dst.ptr) = {};
}
void STDMETHODCALLTYPE srv(Device* dev, Resource* res, const D3D12_SHADER_RESOURCE_VIEW_DESC* desc, Cpu dst) {
    MakeSrv::original(dev)(dev, res, desc, dst);
    invalidate(dst);
}
void STDMETHODCALLTYPE uav(Device* dev, Resource* res, Resource* count, const D3D12_UNORDERED_ACCESS_VIEW_DESC* desc, Cpu dst) {
    MakeUav::original(dev)(dev, res, count, desc, dst);
    invalidate(dst);
}
void propagate(UINT nd, const Cpu* dst, const UINT* ds, UINT ns, const Cpu* src, const UINT* ss, HeapType type) {
    if (type != D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV || !dst || !src) return;
    // Walk only the requested ranges. Bound each critical section, not the
    // entire copy. A range boundary consumes no descriptor budget.
    UINT i = 0, j = 0, a = 0, b = 0;
    while (i < nd && j < ns) {
        std::lock_guard lock(descriptor_mutex);
        for (UINT k = 0; k < 256 && i < nd && j < ns; ) {
            if (a == (ds ? ds[i] : 1u)) { ++i; a = 0; continue; }
            if (b == (ss ? ss[j] : 1u)) { ++j; b = 0; continue; }
            ++k;
            const auto s = src[j].ptr+UINT64(b++)*stride, d = dst[i].ptr+UINT64(a++)*stride;
            const auto v = view(s);
            if (v.handle == s) view(d) = {d, v.address, ++descriptor_id, v.size};
            else if (view(d).handle == d) view(d) = {};
        }
    }
}
void STDMETHODCALLTYPE copies(Device* dev, UINT nd, const Cpu* dst, const UINT* ds, UINT ns, const Cpu* src, const UINT* ss, HeapType t) {
    Copies::original(dev)(dev, nd, dst, ds, ns, src, ss, t);
    propagate(nd, dst, ds, ns, src, ss, t);
}
void STDMETHODCALLTYPE simple(Device* dev, UINT n, Cpu d, Cpu s, HeapType t) {
    Simple::original(dev)(dev, n, d, s, t);
    propagate(1, &d, &n, 1, &s, &n, t);
}
void STDMETHODCALLTYPE heaps(List* l, UINT n, Heap* const* h) {
    SetHeaps::original(l)(l, n, h);
    Span info{};
    for (UINT i = 0; h && i<n; ++i) if (h[i]) {
        auto desc = h[i]->GetDesc();
        if (desc.Type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV && (desc.Flags&D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE))
            info = {h[i]->GetCPUDescriptorHandleForHeapStart().ptr, h[i]->GetGPUDescriptorHandleForHeapStart().ptr, desc.NumDescriptors};
    }
    std::lock_guard lock(state_mutex);
    auto it = lists.find(l);
    if (it == lists.end()) return;
    auto& r = it->second.trace;
    if (r.heap.cpu != info.cpu || r.heap.gpu != info.gpu || r.heap.count != info.count) r.table = 0;
    r.heap = info;
}
void STDMETHODCALLTYPE table(List* l, UINT slot, Gpu h) {
    SetTable::original(l)(l, slot, h);
    std::lock_guard lock(state_mutex);
    auto it = lists.find(l);
    if (it == lists.end()) return;
    auto& r = it->second.trace;
    if (slot != r.layout.slot) return;
    r.table = 0;
    const auto& heap = r.heap;
    if (!stride || !heap.cpu || !heap.gpu || h.ptr<heap.gpu || (h.ptr-heap.gpu)%stride) return;
    const auto index = (h.ptr-heap.gpu)/stride;
    if (index >= heap.count || r.layout.index >= heap.count-index) return;
    r.table = heap.cpu+(index+r.layout.index)*stride;
}
void inspect(Root* root, const void* bytes, SIZE_T size) {
    ComPtr<ID3D12VersionedRootSignatureDeserializer> reader;
    const D3D12_VERSIONED_ROOT_SIGNATURE_DESC* desc{};
    if (!bytes || FAILED(D3D12CreateVersionedRootSignatureDeserializer(bytes, size, IID_PPV_ARGS(&reader))) ||
        FAILED(reader->GetRootSignatureDescAtVersion(D3D_ROOT_SIGNATURE_VERSION_1_0, &desc)) || !desc) return;
    TableLayout binding{UINT_MAX, 0};
    unsigned matches = 0;
    const auto& d = desc->Desc_1_0;
    if (!(d.Flags&D3D12_ROOT_SIGNATURE_FLAG_DENY_VERTEX_SHADER_ROOT_ACCESS))
        for (UINT i = 0; i<d.NumParameters; ++i) {
            const auto& p = d.pParameters[i];
            if (p.ParameterType != D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE ||
                (p.ShaderVisibility != D3D12_SHADER_VISIBILITY_VERTEX && p.ShaderVisibility != D3D12_SHADER_VISIBILITY_ALL)) continue;
            UINT64 offset = 0;
            for (UINT j = 0; j<p.DescriptorTable.NumDescriptorRanges; ++j) {
                const auto& r = p.DescriptorTable.pDescriptorRanges[j];
                if (r.OffsetInDescriptorsFromTableStart != UINT_MAX) offset = r.OffsetInDescriptorsFromTableStart;
                if (r.RangeType == D3D12_DESCRIPTOR_RANGE_TYPE_CBV && !r.RegisterSpace && r.BaseShaderRegister <= 3 &&
                    3-r.BaseShaderRegister<r.NumDescriptors && offset<UINT_MAX-3)
                {
                    ++matches;
                    binding = {i, static_cast<UINT>(offset)+3-r.BaseShaderRegister};
                }
                offset += r.NumDescriptors;
            }
        }
    if (matches != 1) binding = {UINT_MAX, 0};
    root->SetPrivateData(layout_tag, sizeof(binding), &binding);
}
bool device_hooks(Device* dev) {
    shadow = std::make_unique<View[]>(capacity);
    stride = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    return stride && MakeCbv::install(dev, cbv) && MakeSrv::install(dev, srv) && MakeUav::install(dev, uav) &&
        Simple::install(dev, simple) && Copies::install(dev, copies);
}

// Immutable source snapshots taken only for an actual submitted copy. Keep the latest
// disjoint regions, evicting ANY previous span overlapping the destination.
constexpr UINT64 cb_alignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
constexpr UINT64 owner_end = unit_offset + sizeof(UINT64);
struct Snapshot {
    UINT64 id{}, dst{}, bytes{}, owner_epoch{}, frame_id{};
    Queue* producer{};
    struct Owner { UINT64 offset, unit; };
    std::vector<Owner> units;
};
Snapshot history[8];

// Signal records the last submitted copy sequence. A matched queue Wait
// proves ordering only through that sequence and only for this producer.
struct Sync {
    ComPtr<Fence> fence_ref;
    UINT64 value{}, through{};
    Queue* producer{};
};
Sync signals[64];
struct Edge { Queue* producer{}; Queue* consumer{}; UINT64 through{}; };
Edge edges[16]{};
unsigned next_edge{}, next_signal{};
void clear_history() {
    for (auto& x : history) x.id = 0;
}
const Snapshot* latest(UINT64 b3) {
    if (!b3 || b3<draw_base || b3 % cb_alignment) return nullptr;
    const auto offset = b3-draw_base;
    for (auto& x : history) if (x.id && x.bytes >= owner_end && offset >= x.dst && offset-x.dst <= x.bytes-owner_end)
        return &x;
    return nullptr;
}
void capture(Queue* q, const Copy& c, std::unique_lock<std::mutex>& state_lock) {
    if (!c.valid || !model_constants_bytes || !c.bytes || c.src>model_constants_size || c.dst>model_constants_size ||
        c.bytes>model_constants_size-c.src || c.bytes>model_constants_size-c.dst || c.dst % cb_alignment ||
        c.bytes>64ull*1024*1024) {
        clear_history(); return;
    }
    for (auto& x : history) if (x.id && x.dst<c.dst+c.bytes && c.dst<x.dst+x.bytes) {
        x.id = 0;
    }
    if (c.bytes<owner_end) return;
    // submission_mutex orders publication against other submits and signals.
    // Keep the sequence unchanged while unlocked so concurrent recordings can
    // match this upload as the next copy. No list references survive the unlock.
    const auto epoch = character_generation, captured_frame = frame;
    const auto* source = model_constants_bytes + c.src;
    static_assert(4 * weight_slots >= 4096 / cb_alignment);
    std::array<UINT64, 4 * weight_slots> offsets;
    size_t count = 0;
    const auto last = c.dst + c.bytes - owner_end;
    if (c.bytes <= 4096) {
        for (UINT64 delta = 0; delta <= c.bytes-owner_end; delta += cb_alignment) offsets[count++] = c.dst+delta;
    } else {
        const auto collect = [&](const Hints& hints) {
            for (const auto address : hints.addresses) {
                const auto offset = address-draw_base;
                if (offset >= c.dst && offset <= last && offset % cb_alignment == 0) offsets[count++] = offset;
            }
        };
        collect(resolved);
        std::lock_guard lock(descriptor_mutex);
        collect(created);
    }
    auto& x = history[(sequence+1)%ARRAYSIZE(history)];
    x.id = 0;
    x.units.resize(count);
    state_lock.unlock();
    std::sort(offsets.begin(), offsets.begin()+count);
    const auto end = std::unique(offsets.begin(), offsets.begin()+count);
    size_t used = 0;
    for (auto it = offsets.begin(); it != end; ++it) {
        UINT64 unit{};
        SIZE_T got{};
        if (!ReadProcessMemory(GetCurrentProcess(), source+(*it-c.dst)+unit_offset, &unit, sizeof(unit), &got) ||
            got != sizeof(unit)) { used = 0; break; }
        x.units[used++] = {*it, unit};
    }
    state_lock.lock();
    ++sequence;
    if (!used || epoch != character_generation || captured_frame != frame) return;
    x.units.resize(used);
    x.dst = c.dst; x.bytes = c.bytes; x.producer = q; x.owner_epoch = epoch; x.frame_id = captured_frame;
    x.id = sequence;
}
void record_copy(List* list, Resource* dst, UINT64 to, Resource* src, UINT64 from, UINT64 bytes) {
    if (!dst || dst->GetGPUVirtualAddress() != draw_base) return;
    const bool ok = src == model_constants.Get() && dst->GetDesc().Width == model_constants_size;
    std::lock_guard lock(state_mutex);
    try {
        auto& s = lists[list];
        if (s.transfers.size() >= 64) { s.bad_transfer = true; return; }
        s.transfers.push_back({from, to, bytes, ok});
    } catch (...) {
        clear_history();
        can_submit_weights = false;
        runtime_ready.store(false);
    }
}
void note_signal(Queue* q, Fence* f, UINT64 value) {
    auto& s = signals[next_signal++%ARRAYSIZE(signals)];
    s.fence_ref = f; s.value = value; s.producer = q; s.through = sequence;
}
void note_wait(Queue* q, Fence* f, UINT64 value) {
    const Sync* found = nullptr;
    for (const auto& s : signals) if (s.fence_ref.Get() == f && s.value == value && s.producer) {
        if (found) return;
        found = &s;
    }
    if (found) edges[next_edge++%ARRAYSIZE(edges)] = {found->producer, q, found->through};
}
bool ordered(const Snapshot& x, Queue* q) {
    if (x.producer == q) return true;
    for (auto& e : edges)
        if (e.producer == x.producer && e.consumer == q && e.through >= x.id) return true;
    return false;
}
// Runtime-owned signals must not acquire submission_mutex recursively.
thread_local bool forwarding{};
HRESULT STDMETHODCALLTYPE signal(Queue* q, Fence* f, UINT64 value) {
    auto next = Signal::original(q);
    if (forwarding) return next(q, f, value);
    std::lock_guard serial(submission_mutex);
    const auto hr = next(q, f, value);
    if (SUCCEEDED(hr)) { std::lock_guard lock(state_mutex); note_signal(q, f, value); }
    return hr;
}
HRESULT STDMETHODCALLTYPE wait(Queue* q, Fence* f, UINT64 value) {
    auto next = Wait::original(q);
    if (forwarding) return next(q, f, value);
    std::lock_guard serial(submission_mutex);
    const auto hr = next(q, f, value);
    if (SUCCEEDED(hr)) { std::lock_guard lock(state_mutex); note_wait(q, f, value); }
    return hr;
}
bool sync_hooks(Queue* q) { return Signal::install(q, signal) && Wait::install(q, wait); }

// Resolve b3 only from an observed VS-visible layout. Never assume a fixed gap.
bool resolve(const ListState& state, UINT count, INT base, DrawTarget target, UINT64 wear, Evidence& t, UINT64& address) {
    address = 0;
    t.handle = state.trace.table;
    if (!state.has_reset || !state.root || !state.trace.confirmed || !t.handle) return false;
    const auto v = lookup(t.handle);
    if (v.handle != t.handle || !v.version || v.size<owner_end || v.size % cb_alignment || v.size>65536 ||
        v.address % cb_alignment || v.address<draw_base || v.size>model_constants_size ||
        v.address-draw_base>model_constants_size-v.size) return false;
    resolved.add(v.address);
    t.recorded_at = sequence;
    t.version = v.version; t.frame_id = frame; t.owner_epoch = character_generation;
    t.part = target.first; t.mesh = target.second; t.wear = wear;
    t.vb = state.vertex.BufferLocation; t.stride = state.vertex.StrideInBytes; t.indices = count; t.base = base;
    if (auto* region = latest(v.address); region && frame >= region->frame_id && frame-region->frame_id <= 1) {
        t.copy = region->id;
        t.previous_frame = frame != region->frame_id;
    }
    address = v.address;
    t.confirmed = true;
    return true;
}
bool same_geometry(const Evidence& a, const Evidence& b) {
    return a.vb == b.vb && a.stride == b.stride && a.indices == b.indices && a.base == b.base;
}
bool unit_at(Queue* q, const Candidate& a, const Candidate& b, UINT64& unit) {
    const auto& x = a.evidence;
    const auto& y = b.evidence;
    if (x.frame_id != frame || y.frame_id != frame || x.owner_epoch != character_generation || y.owner_epoch != character_generation) {
        return false;
    }
    const auto b3 = std::get<2>(a.key);
    {
        std::lock_guard lock(descriptor_mutex);
        if (!current(x) || !current(y)) return false;
    }
    const auto* batch = latest(b3);
    if (!batch) return false;
    // When recording preceded the upload, only accept the very next observed
    // snapshot, already submitted and ordered before this graphics submission.
    const auto compatible = [&](const Evidence& t) {
        if (t.copy == batch->id) return true;
        // A previous-frame binding may be refreshed once. A same-frame
        // overwrite, skipped serial or unordered refresh remains ambiguous.
        return (!t.copy || t.previous_frame) && batch->frame_id == frame && batch->id == t.recorded_at+1;
    };
    if (!compatible(x) || !compatible(y) || batch->owner_epoch != character_generation ||
        frame<batch->frame_id || frame-batch->frame_id>1) return false;
    if (!ordered(*batch, q)) return false;
    const auto offset = b3-draw_base;
    const auto it = std::lower_bound(batch->units.begin(), batch->units.end(), offset,
        [](const Snapshot::Owner& owner, UINT64 key) { return owner.offset < key; });
    if (it == batch->units.end() || it->offset != offset) return false;
    unit = it->unit;
    return true;
}

bool agrees(Queue* queue, const Candidate& a, const Candidate& b) {
    const auto& x = a.evidence;
    const auto& y = b.evidence;
    if (!x.confirmed || !y.confirmed || !same_geometry(x, y) || x.part != y.part || x.mesh != y.mesh ||
        x.wear != y.wear || x.part >= MHWI_EQUIPMENT_SLOTS || equipment_catalogue(x.part).generation != x.wear)
        return false;
    UINT64 unit{};
    if (!unit_at(queue, a, b, unit)) return false;
    if (!unit || unit != equipment_owner(x.part)) return false;
    for (unsigned i = 0; i<MHWI_EQUIPMENT_SLOTS; ++i) if (i != x.part && unit == equipment_owner(i)) {
        return false;
    }
    return true;
}
}
