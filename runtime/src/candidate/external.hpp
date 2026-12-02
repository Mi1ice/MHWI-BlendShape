#pragma once
#include "b1_storage.hpp"
#include <bitset>

namespace b1 {
using namespace b0;
using Queue=ID3D12CommandQueue;
struct Publisher {
    Id manager{},generation{},wear{},load{},revision{},unit{},record{};
    unsigned root{};
    bool operator==(const Publisher&) const = default;
};
#include "work_types.inc"
struct ExternalList { List* address{}; Id generation{}; std::array<Key,3> keys{}; bool closed{}; };
struct Domain { ComPtr<Queue> queue; ComPtr<ID3D12Fence> fence; Id issued{}; };
struct Flight {Id serial{}; std::array<Key,3> keys{}; unsigned queue{}; bool active{}; };
class Adapter {
    Pool storage;
    std::mutex mutex;
    #include "policy_state.inc"
    std::array<ExternalList,16> lists{};
    std::array<Domain,2> queues{};
    struct Use {Id epoch{};unsigned recording{},forwarding{};std::array<Id,2> last{};};
    std::array<Use,3> use{};
    ComPtr<ID3D12Device> device;
    const std::atomic<bool>* globalStop;
    const char* failure{};
    void stop(const char* why) noexcept {if(!failure) failure=why;}
    ExternalList* find(List* address) {
        for(auto& l:lists) if(l.address==address) return &l;
        return nullptr;
    }
    void drop(ExternalList& l) {
        for(auto k:l.keys) if(k.occupancy) --use[k.slot].recording;
        l={};
    }
public:
    Adapter(ID3D12Device* d,std::shared_ptr<const Asset> a,Pairing matched,std::ostream* trace=nullptr,const std::atomic<bool>* stopped=nullptr):storage(d,a,matched.asset,{},trace),pairing(matched),journal(trace),device(d),globalStop(stopped){
        for(auto& q:queues)hr(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&q.fence)),"external_fence");
    }
    bool ownsUpload(List* l) const {return l==storage.privateUploadList();}
    bool ownsUpload(Queue* q) const {return q==storage.privateUploadQueue();}
    const char* reason(){std::lock_guard lock(mutex);return failure;}
    void quarantine(const char* why){std::lock_guard lock(mutex);stop(why);}
#include "policy.inc"
    bool cycling{};
    void enableCycle(){std::lock_guard lock(mutex);require(!failure,"isolated");cycling=true;}
    Point prefetch(Demand d){
        std::unique_lock lock(mutex);require(!failure && lookup(d),"invalid_prefetch");
        auto g=reserveContent(d,lock);
        auto& u=use[g.key.slot];
        if(u.epoch!=g.key.occupancy){u={};u.epoch=g.key.occupancy;}
        auto p=storage.uploadPoint(g);storage.finish(g);return p;
    }
    bool uploaded(Point p) {return storage.done(p);}
#ifdef EXP086_TEST_SEAMS
    void deliverTestReceipt(Group id,Id point){std::lock_guard held(mutex);storage.commitWrite(id,point);}
#endif

    void closed(List* ptr,Id gen,HRESULT result) {
        std::lock_guard lock(mutex);
        if(auto l=find(ptr)){
            if(l->generation!=gen || FAILED(result))stop("native_close_unknown");
            else {l->closed=true;event("close_list",gen);}
        }
    }
    void ended(List* ptr,Id gen,bool confirmed) {
        std::lock_guard lock(mutex);
        if(auto l=find(ptr)){
            if(l->generation!=gen){stop("native_generation_ambiguous");return;}
            if(confirmed){event("end_list",gen);drop(*l);}
        }
    }
    Flight before(Queue* q,UINT count,ID3D12CommandList*const* batch) {
        std::lock_guard lock(mutex);
        Flight f{};
        for(UINT i=0;i<count;++i) {
            for(const auto& l:lists) if(l.address && static_cast<ID3D12CommandList*>(l.address)==batch[i]){
                if(!f.serial) {
                    if(submitSerial==UINT64_MAX)stop("submission_identity_exhausted");
                    else f.serial=++submitSerial;
                }
                event("submit_list",f.serial,l.generation);
                if(!l.closed)stop("execute_open_list");
                for(auto key:l.keys) if(key.occupancy) {
                    if(key.occupancy!=use[key.slot].epoch)stop("submit_occupancy_mismatch");
                    f.keys[key.slot]=key;
                }
            }
        }
        if(std::none_of(f.keys.begin(),f.keys.end(),[](Key k){return k.occupancy!=0;}))return f;
        for(auto k:f.keys) if(k.occupancy)++use[k.slot].forwarding;
        f.active=true;
        for(unsigned i=0;i<queues.size();++i) {
            auto& d=queues[i];
            if(d.queue && d.queue.Get()!=q)continue;
            if(!d.queue){
                d.queue=q;
            }
            f.queue=i;
            for(auto k:f.keys) if(k.occupancy)event("forward",f.serial,i,k.slot,k.occupancy);
            return f;
        }
        stop("untracked_queue");f.queue=UINT_MAX;return f;
    }
#include "signals.inc"
    struct Audit {unsigned groups{},recordings{},transfers{};std::array<Id,2> last{},complete{};bool gpuDone{};};
    Audit audit(Key k) {
        std::lock_guard lock(mutex);
        require(k.slot<use.size() && k.occupancy && use[k.slot].epoch==k.occupancy,"unknown_key");
        auto& u=use[k.slot];Audit a{};
        for(auto& g:work) if(g.pin.id && g.pin.key==k)++a.groups;
        a.recordings=u.recording;a.transfers=u.forwarding;a.last=u.last;
        a.gpuDone=SUCCEEDED(device->GetDeviceRemovedReason());
        for(unsigned i=0;i<queues.size();++i){
            auto& d=queues[i];
            a.complete[i]=d.fence?d.fence->GetCompletedValue():0;
            if(a.complete[i]==UINT64_MAX)stop("unknown_fence_value");
            a.gpuDone=a.gpuDone && a.complete[i]!=UINT64_MAX && a.complete[i]>=u.last[i];
        }
        return a;
    }
    struct Summary {size_t writes{},rewrites{};unsigned work{},recordings{},forward{};
        Id uploadLast{},uploadDone{};std::array<Id,2> last{},done{};bool complete{};};
    Summary closeout(){
        std::lock_guard held(mutex);Summary s{};s.writes=storage.writes;s.rewrites=storage.rewrites;
        for(auto& w:work)if(w.token.prepare)++s.work;
        for(auto& u:use){s.recordings+=u.recording;s.forward+=u.forwarding;
            for(unsigned i=0;i<2;++i)s.last[i]=std::max(s.last[i],u.last[i]);}
        std::tie(s.uploadLast,s.uploadDone)=storage.uploadStatus();
        s.complete=!failure && !s.work && !s.recordings && !s.forward && s.uploadDone!=UINT64_MAX &&
            s.uploadLast<=s.uploadDone && SUCCEEDED(device->GetDeviceRemovedReason());
        for(unsigned i=0;i<2;++i){s.done[i]=queues[i].fence->GetCompletedValue();
            s.complete=s.complete && s.done[i]!=UINT64_MAX && s.done[i]>=s.last[i];}
        return s;
    }
    size_t writes() {std::lock_guard lock(mutex);return storage.writes;}
    size_t rewrites() {std::lock_guard lock(mutex);return storage.rewrites;}
};
}
