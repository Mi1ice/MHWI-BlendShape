#pragma once
#include "content.hpp"
#include <d3d12.h>
#include <wrl/client.h>
#include <bitset>
#include <functional>

namespace b0 {
using Microsoft::WRL::ComPtr;
using Buffer = ComPtr<ID3D12Resource>;
using List = ID3D12GraphicsCommandList;
using Allocator = ID3D12CommandAllocator;
inline void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}
inline void hr(HRESULT result, const char* reason) { require(SUCCEEDED(result),reason); }
inline Buffer makeBuffer(ID3D12Device* d, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state, size_t bytes) {
    Buffer r;
    D3D12_HEAP_PROPERTIES properties{};
    properties.Type=heap;
    properties.CreationNodeMask=properties.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=bytes;desc.Height=1;desc.DepthOrArraySize=desc.MipLevels=1;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.SampleDesc.Count=1;
    hr(d->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&r)),"create_buffer");
    return r;
}
struct Point { unsigned queue; Id value; };

// The queue and its fence are paired for their entire lifetime. All Execute +
// Signal pairs on one queue pass through this lock, including uploads.
class Timeline {
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12Fence> fence;
    std::mutex order;
    Id issued{};
public:
    void create(ID3D12Device* d) {
        D3D12_COMMAND_QUEUE_DESC desc{};
        hr(d->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue)),"create_queue");
        hr(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"create_fence");
    }
    ID3D12CommandQueue* nativeQueue() const {return queue.Get();}
    Id completed() const { return fence->GetCompletedValue(); }
    // The upload reservation owns this private queue until the operation's
    // receipt is committed. No other uploader may issue or signal on it.
    Id submitUpload(List* list) {
        require(issued<UINT64_MAX-1,"fence_exhausted");
        ID3D12CommandList* batch[]{list};
        queue->ExecuteCommandLists(1,batch);
#ifdef EXP086_UPLOAD_RESULT_LOST
        require(!EXP086_UPLOAD_RESULT_LOST(),"missing_upload_signal");
#endif
        hr(queue->Signal(fence.Get(),++issued),"queue_signal_failed");
        return issued;
    }

};
struct Key {
    unsigned slot{};
    Id occupancy{};
    bool operator==(const Key&) const = default;
};
struct Group { Id id{}; Ticket ticket{}; Key key{}; bool operator==(const Group&) const = default; };
enum class Phase { empty, reserved, writing, uploading, ready, held, waitingGPU, reusable, isolated };
struct Slot {
    Buffer vb;
    Id occupancy{}, content{}, upload{};
    unsigned groups{}, lists{}, transfers{};
    std::array<Id,2> last{};
    Phase phase=Phase::empty;
};
class Pool {
    static constexpr unsigned slotCount=3;
    ComPtr<ID3D12Device> device;
    std::array<Timeline,2> queues;
    std::array<Slot,slotCount> slots;
    std::array<Group,19> groups{};

    Buffer staging;
    ComPtr<Allocator> uploadAlloc;
    ComPtr<List> uploadList;
    Id stagingUse{}, nextGroup{}, nextRecording{};
    unsigned cursor{};
    size_t byteSize;
    std::mutex m;
    bool halted{};
    Catalog catalog;
    // Test seams only replace the device-status reading; production uses the device.
    std::function<HRESULT()> deviceStatus;
    std::ostream* audit;
    template<class... Fields> void log(const char* event,Fields... fields) {
        if(!audit) return;
        *audit<<event;
        ((*audit<<' '<<fields),...);
        *audit<<'\n';
        if(!*audit) isolate("audit_incomplete");
    }

    [[noreturn]] void isolate(const char* why) {
        halted=true;
        for(auto& s:slots) s.phase=Phase::isolated;
        throw std::runtime_error(why);
    }
    std::array<Id,2> progress() {
        require(!halted,"quarantined");
        const std::array<Id,2> p{queues[0].completed(),queues[1].completed()};
        if(p[0]==UINT64_MAX || p[1]==UINT64_MAX || FAILED(deviceStatus()))
            isolate("device_or_fence_unknown");
        return p;
    }
    void refresh(const std::array<Id,2>& p) {
        for(auto& s:slots) {
            if(!s.content || (writer.id && writer.key.slot==unsigned(&s-slots.data())))continue;
            if(s.upload>p[0]) { s.phase=Phase::uploading; continue; }
            if(s.groups || s.lists || s.transfers) s.phase=s.lists || s.transfers ? Phase::held : Phase::ready;
            else if(s.last[0]>p[0] || s.last[1]>p[1]) s.phase=Phase::waitingGPU;
            else s.phase=Phase::reusable;
        }
    }
    Group& group(Group g) {
        for(auto& v:groups) if(v.id && v==g) return v;
        throw std::runtime_error("stale_group");
    }
    Group writer{};
public:
    size_t writes{}, rewrites{}, groupsIssued{}, submits{}, peakForwarding{};
    size_t requests{}, frozen{}, reservations{};
    size_t allocationBytes{};
    Pool(ID3D12Device* d, std::shared_ptr<const Asset> input, Revision revision, std::function<HRESULT()> status={},std::ostream* trace=nullptr)
        :device(d),byteSize(input->base->size()),catalog(input,revision),
         deviceStatus(status ? std::move(status) : std::function<HRESULT()>([d]{return d->GetDeviceRemovedReason();})),audit(trace) {
        for(auto& q:queues) q.create(d);
        for(auto& s:slots) s.vb=makeBuffer(d,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COMMON,byteSize);
        staging=makeBuffer(d,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ,byteSize);
        const auto desc=staging->GetDesc();
        allocationBytes=(slots.size()+1)*d->GetResourceAllocationInfo(0,1,&desc).SizeInBytes;
        hr(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&uploadAlloc)),"allocator");
        hr(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,uploadAlloc.Get(),nullptr,IID_PPV_ARGS(&uploadList)),"list");
        hr(uploadList->Close(),"initial_close");
    }
    // Destruction is permitted only after CPU borrows and all actual GPU uses
    // have ended. Diagnostic isolation intentionally retains the one session
    // to process exit. An unsafe early destruction cannot release its COM refs.
    ~Pool() {
        if(halted) std::terminate();

        for(const auto& s:slots) if(s.groups || s.transfers || s.lists ||
            !done({0,s.last[0]}) || !done({1,s.last[1]})) std::terminate();
    }
    Ticket freeze(Revision rev,Weights w) {
        std::lock_guard l(m);++requests;progress();
        auto t=catalog.freeze(rev,w);++frozen;log("freeze",t.serial,rev.model,rev.author);
        return t;
    }
    bool forget(Ticket t) {std::lock_guard l(m);return catalog.forget(t);}
    void invalidate(bool model) {std::lock_guard l(m);catalog.invalidate(model);}
    void bind(Revision rev,std::shared_ptr<const Asset> paired) {
        std::lock_guard l(m);progress();
        require(paired && paired->base->size()==byteSize,"layout_capacity");
        catalog.bind(rev,std::move(paired));
    }
#include "upload.inc"
    std::pair<Id,Id> uploadStatus(){
        std::lock_guard l(m);return {writer.id?UINT64_MAX:stagingUse,queues[0].completed()};
    }
    List* privateUploadList() const {return uploadList.Get();}
    ID3D12CommandQueue* privateUploadQueue() const {return queues[0].nativeQueue();}
    // Only exposed through B1 while its own physical reservation remains held.
    ID3D12Resource* pinnedResource(Group g) {
        std::lock_guard lock(m);
        auto p=progress(); group(g);catalog.resolve(g.ticket);
        auto& s=slots.at(g.key.slot);
        require(s.occupancy==g.key.occupancy && s.content==g.ticket.serial && s.groups,"stale_occupancy");
        require(s.upload<=p[0],"upload_pending");
        return s.vb.Get();
    }
    Point uploadPoint(Group g) {
        std::lock_guard l(m);group(g);return {0,slots[g.key.slot].upload};
    }
    bool done(Point p) const {
        if(p.queue>=queues.size()) return false;
        auto completed=queues[p.queue].completed();
        return completed!=UINT64_MAX && completed>=p.value;
    }
    void finish(Group g) {
        std::lock_guard l(m);progress();auto& v=group(g);--slots[v.key.slot].groups;v={};log("finish",g.id);
    }
    Phase phase(Key k) {
        std::lock_guard l(m);
        require(k.slot<slotCount && k.occupancy && slots[k.slot].occupancy==k.occupancy,"stale_occupancy");
        if(!halted) refresh(progress());
        return slots[k.slot].phase;
    }

};
}
