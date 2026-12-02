// Shared by the D2 callbacks and the offline join test. This table holds logical
// tickets only. The accepted adapter owns all work pins, generations and fences.
#pragma once
#include "external.hpp"
namespace live_work {
using namespace b1;
struct Member { Id birth{},version{},generation{},unit{},record{},publication{},prepare{};unsigned slot{},worker{}; };
struct Choice {Demand demand{}; Id published{};};
struct Active {WorkId work{}; Id published{};};
class Bridge {
    Adapter& pool;
    std::mutex lock;
    std::array<Choice,8> choices{};
    std::array<Active,16> batches{};
    static bool matches(const Demand& d,const Member& t) {
        return t.version==d.content.serial && t.generation==d.source.generation && t.slot==d.source.root &&
               t.unit==d.source.unit && t.record==d.source.record;
    }
    Active* active(const Member& t) {
        for(auto& a:batches)if(a.work.prepare && a.work.prepare==t.prepare &&
            a.published==t.publication && matches(a.work.demand,t))return &a;
        return nullptr;
    }
public:
    explicit Bridge(Adapter& p):pool(p){}
    Demand freeze(Publisher owner,Revision revision,Weights weights) {
        std::lock_guard guard(lock);
        // A concrete root publication is associated when its checked store is
        // observed. The logical service serial at the first producer is separate.
        auto d=pool.freeze(owner,owner.generation,revision,weights);
        Choice* dest=nullptr;
        for(auto& c:choices) {
            if(!c.demand.content.serial){dest=&c;break;}
            bool working=false;
            for(const auto& a:batches)if(a.work.prepare && a.work.demand==c.demand)working=true;
            if(!working && (!dest || dest->demand.publication>c.demand.publication))dest=&c;
        }
        require(dest,"logical_join_capacity");
        *dest={d,0};return d;
    }
    void publish(Id manager,Id publication,const Member& t) {
        if(!t.version)return;
        std::lock_guard guard(lock);
        for(auto& c:choices)if(matches(c.demand,t) && manager==c.demand.source.manager && publication){
            require(!c.published || c.published==publication,"root_republished");
            c.published=publication;return;
        }
        throw std::runtime_error("unmatched_publication");
    }
    void ready(Id manager,Id publication,Id prepare,unsigned workers,std::span<const Member> all) {
        std::unique_lock guard(lock);
        std::array<Birth,8> births{};unsigned count{};Choice* found=nullptr;
        require(workers && workers<=8,"worker_count");
        for(const auto& t:all) {
            if(!t.version)continue;
            require(t.prepare==prepare && t.publication==publication && count<births.size(),"unmatched_work");
            Choice* c=nullptr;
            for(auto& choice:choices)if(choice.published==publication && matches(choice.demand,t) &&
                choice.demand.source.manager==manager)c=&choice;
            require(c && (!found || found==c),"unknown_frozen_content");
            found=c;births[count++]={t.birth,t.worker};
        }
        if(!count)return;
        for(auto& a:batches)require(!a.work.prepare || a.work.prepare!=prepare,"duplicate_live_prepare");
        for(auto& a:batches)if(!a.work.prepare){
            const auto demand=found->demand;
            a={{demand,prepare},publication};
            guard.unlock();
            // The observed prepare precedes its dispatch. Keep its table entry
            // reserved while the resource operation is allowed to reenter.
            const auto receipt=pool.prepare(demand,demand.source,prepare,(1u<<workers)-1,std::span(births.data(),count));
            guard.lock();
            require(a.work==receipt && a.published==publication,"prepare_receipt_changed");
            return;
        }
        throw std::runtime_error("active_work_capacity");
    }
    ID3D12Resource* borrow(const Member& t,List* list,Id generation,Group& evidence) {
        std::lock_guard guard(lock);auto a=active(t);
        require(a,"no_matching_work");
        auto p=pool.lease(a->work,{t.birth,t.worker},list,generation,evidence);
        require(p,"lease_unavailable");return p;
    }
    void recorded(const Member& t,List* list,Id generation) {
        std::lock_guard guard(lock);auto a=active(t);
        require(a && pool.handoff(a->work,{t.birth,t.worker},list,generation),"draw_handoff");
    }
    void returned(Id prepare,Id publication,unsigned worker) {
        std::lock_guard guard(lock);
        for(auto& a:batches)if(a.work.prepare==prepare && prepare){
            require(a.published==publication && pool.returned(a.work,worker),"invalid_worker_return");return;
        }
    }
    void ended(Id prepare,Id publication) {
        std::lock_guard guard(lock);
        for(auto& a:batches)if(a.work.prepare==prepare && prepare){
            require(a.published==publication && pool.finishWork(a.work),"invalid_work_end");a={};return;
        }
    }
};
}
