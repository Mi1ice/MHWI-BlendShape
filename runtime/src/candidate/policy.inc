private:
    Service* lookup(Demand d) {
        for(auto& s:directory) if(d.content.serial && s.demand==d)return &s;
        return nullptr;
    }
    Batch* lookup(WorkId id) {
        for(auto& w:work) if(w.pin.id && w.token==id)return &w;
        return nullptr;
    }
    bool writable(unsigned slot,Id epoch) {
        auto& u=use.at(slot);
        require(!failure && (!globalStop || !globalStop->load()),"admission_stopped");
        if(u.epoch!=epoch || FAILED(device->GetDeviceRemovedReason())) {
            stop("unknown_resource_identity");throw std::runtime_error(failure);
        }
        std::array<Id,2> complete{};
        bool ok=!u.recording && !u.forwarding;
        for(unsigned q=0;q<queues.size();++q) {
            complete[q]=queues[q].fence?queues[q].fence->GetCompletedValue():0;
            if(complete[q]==UINT64_MAX || (u.last[q] && !queues[q].fence)) {
                stop("unknown_queue_completion");throw std::runtime_error(failure);
            }
            ok=ok && complete[q]>=u.last[q];
        }
        event("external_guard",slot,epoch,u.recording,u.forwarding,u.last[0],complete[0],u.last[1],complete[1],ok);
        return ok && !failure;
    }
    [[noreturn]] void refuse(Service* s,const char* why) {
        event("denied",s?s->demand.content.serial:0,why);
        if(!s || s->exposed) stop(why);
        throw std::runtime_error(why);
    }
    Group reserveContent(Demand d,std::unique_lock<std::mutex>& held) {
        auto op=storage.reserveWrite(d.content,[&](unsigned slot,Id epoch){return (!epoch || cycling) && writable(slot,epoch);});
        if(!op.target)return op.pin;
        auto* service=lookup(d);
        ++service->working; // Keep this exact snapshot until the receipt is committed.
        auto& useState=use.at(op.pin.key.slot);
        useState={};useState.epoch=op.pin.key.occupancy;
        held.unlock();
        Id point{};
        try {point=storage.submitWrite(op);}
        catch(...){held.lock();stop("upload_unknown");throw;}
        held.lock();
        require(lookup(d)==service && service->working,"upload_identity_changed");
        storage.commitWrite(op.pin,point);
#ifdef EXP086_TEST_SEAMS
        observedUpload(op.pin,point);
#endif
        --service->working;
        require(!failure && (!globalStop || !globalStop->load()),"admission_stopped");
        return op.pin;
    }
public:
    // One owner stream per session. The observer supplies verified live owner and
    // revision before this call. Monotonic birth/publication prevent resurrection.
    Demand freeze(Publisher p,Id publication,Revision asset,Weights weights) {
        std::lock_guard lock(mutex);
        require(!failure && (!globalStop || !globalStop->load()),"admission_stopped");
        require(p.manager && p.wear && p.load && p.unit && p.record && p.root<2 && pairing.owns(p),"invalid_source");
        require(p.generation>lastProduction && publication>lastPublication,"old_production");
        require(asset==pairing.asset,"stale_revision");
        for(auto v:weights)require(std::isfinite(v) && v>=0 && v<=1,"weight_range");
        auto* dest=static_cast<Service*>(nullptr);
        for(auto& s:directory) {
            if(!s.demand.publication){dest=&s;break;}
            if(!s.working && (!dest || s.demand.publication<dest->demand.publication))dest=&s;
        }
        require(dest,"active_directory_capacity");
        if(dest->demand.publication) {
            const auto old=dest->demand.content;
            if(std::count_if(directory.begin(),directory.end(),[&](const Service& entry){return entry.demand.content==old;})==1)
                require(storage.forget(old),"catalog_diverged");
            event("evict",dest->demand.content.serial,dest->working);
            *dest={};
        }
        b0::Ticket ticket{};
        for(const auto& entry:directory)if(entry.demand.content.serial && entry.weights==weights){ticket=entry.demand.content;break;}
        if(!ticket.serial)ticket=storage.freeze(asset,weights);
        dest->weights=std::move(weights);
        dest->demand={p,publication,ticket};
        lastProduction=p.generation;lastPublication=publication;
        event("logical",ticket.serial,p.generation,publication,p.root,p.manager,p.wear,p.load,p.revision,
              p.unit,p.record,asset.model,asset.author);
        return dest->demand;
    }
    WorkId prepare(Demand d,Publisher observed,Id prepareId,unsigned workers,std::span<const Birth> births) {
        std::unique_lock lock(mutex);
        require(!failure && (!globalStop || !globalStop->load()),"admission_stopped");
        auto* s=lookup(d);
        if(!s)refuse(nullptr,"expired_or_mismatched_ticket");
        if(d.source!=observed || !pairing.owns(observed))refuse(s,"observed_identity_mismatch");
        if(s->stockOnly)refuse(s,"stock_locked");
        if(prepareId<=lastPrepare || !workers || workers>255 || births.empty() || births.size()>8)
            refuse(s,"invalid_prepare");
        Batch candidate{};
        candidate.token={d,prepareId};candidate.workers=workers;
        for(size_t i=0;i<births.size();++i) {
            auto b=births[i];
            if(!b.id || b.worker>=8 || !(workers&(1u<<b.worker)))refuse(s,"invalid_member");
            for(size_t j=0;j<i;++j)if(births[j].id==b.id)refuse(s,"ambiguous_birth");
            candidate.receipts[i].birth=b;
        }
        lastPrepare=prepareId;
        auto dest=std::find_if(work.begin(),work.end(),[](auto& w){return !w.token.prepare;});
        if(dest==work.end())refuse(s,"work_capacity");
        dest->token=candidate.token;
        try {
            candidate.pin=reserveContent(d,lock);
        } catch(const std::runtime_error& e) {
            *dest={};
            const auto why=std::string_view(e.what());
            if(why=="pool_capacity")refuse(s,"pool_capacity");
            if(why=="writer_busy")refuse(s,"writer_busy");
            stop("storage_unconfirmed");throw;
        }
        auto k=candidate.pin.key;
        if(use[k.slot].epoch!=k.occupancy) {use[k.slot]={};use[k.slot].epoch=k.occupancy;}
        *dest=candidate;++s->working;
        event("batch",prepareId,d.content.serial,candidate.pin.id,k.slot,k.occupancy,workers,births.size());
        for(auto b:births)event("birth",prepareId,b.id,b.worker);
        return candidate.token;
    }
    // Called after the ordinary identity/layout checks and before any private IA
    // binding. The caller can use the borrow only within this recording.
    ID3D12Resource* lease(WorkId id,Birth b,List* list,Id gen,Group& evidence) {
        std::lock_guard lock(mutex);
        if(failure)return nullptr;
        auto w=lookup(id);auto s=lookup(id.demand);
        if(!w || !s || !list || !gen){stop("unknown_work");return nullptr;}
        if(s->stockOnly)return nullptr;
        auto hit=std::find_if(w->receipts.begin(),w->receipts.end(),[&](auto& r){return b.id && r.birth==b;});
        if(hit==w->receipts.end() || hit->list || (w->returned&(1u<<b.worker))){
            stop("ambiguous_handoff");return nullptr;
        }
        auto key=w->pin.key;
        auto l=find(list);
        if(!l)for(auto& entry:lists)if(!entry.address){entry={list,gen};l=&entry;break;}
        if(!l || l->generation!=gen || l->closed || use[key.slot].epoch!=key.occupancy ||
           (l->keys[key.slot].occupancy && l->keys[key.slot]!=key)){stop("unaccounted_recording");return nullptr;}
        ID3D12Resource* vb{};
        try {vb=storage.pinnedResource(w->pin);} catch(...) {stop("upload_or_occupancy_unconfirmed");return nullptr;}
        if(!l->keys[key.slot].occupancy){l->keys[key.slot]=key;++use[key.slot].recording;}
        hit->list=list;hit->generation=gen;s->exposed=true;evidence=w->pin;
        event("lease",id.prepare,b.id,gen,key.slot,key.occupancy);
        return failure?nullptr:vb;
    }
    bool handoff(WorkId id,Birth b,List* list,Id gen) {
        std::lock_guard lock(mutex);auto w=lookup(id);
        if(w)for(auto& r:w->receipts)
            if(b.id && r.birth==b && list && r.list==list && gen && r.generation==gen && !r.handed){
                r.handed=true;event("handoff",id.prepare,b.id,gen);return true;
            }
        return false;
    }
    // A group locked to stock before any exposure can discharge a known job
    // after the caller actually recorded its ordinary draw.
    bool handedOriginal(WorkId id,Birth b,List* list,Id gen) {
        std::lock_guard lock(mutex);auto w=lookup(id);auto s=lookup(id.demand);
        if(failure || !w || !s || !s->stockOnly || s->exposed || !list || !gen)return false;
        for(auto& r:w->receipts)if(b.id && r.birth==b && !r.list && !r.handed){
            r.list=list;r.generation=gen;r.handed=true;event("original_handoff",id.prepare,b.id,gen);return true;
        }
        return false;
    }
    bool returned(WorkId id,unsigned worker) {
        std::lock_guard lock(mutex);auto w=lookup(id);
        if(!w || worker>=8)return false;
        unsigned mask=1u<<worker;
        if(!(w->workers&mask) || (w->returned&mask))return false;
        for(auto& r:w->receipts)if(r.birth.id && r.birth.worker==worker && !r.handed)return false;
        w->returned|=mask;event("worker_return",id.prepare,worker);return true;
    }
    bool finishWork(WorkId id) {
        std::lock_guard lock(mutex);auto w=lookup(id);
        if(!w || w->returned!=w->workers)return false;
        auto s=lookup(id.demand);
        if(!s || !s->working){stop("lost_logical_work");return false;}
        storage.finish(w->pin);--s->working;*w={};event("work_end",id.prepare);
        return true;
    }
    // An actual stock fallback is a terminal service decision for this group.
    // Retired-ticket history is bounded: if unknown, conservatively stop new groups.
    void fallback(Demand d) {
        std::lock_guard lock(mutex);auto s=lookup(d);
        if(!s || s->exposed)stop("possible_mixed_group");
        if(s)s->stockOnly=true;
        event("stock",d.content.serial,!s || s->exposed);
    }
    bool drained() {
        std::lock_guard lock(mutex);
        if(failure || FAILED(device->GetDeviceRemovedReason()))return false;
        for(auto& w:work)if(w.token.prepare)return false;
        for(auto& s:directory)if(s.working)return false;
        for(auto& u:use){
            if(u.recording || u.forwarding)return false;
            for(unsigned q=0;q<queues.size();++q)if(u.last[q]){
                if(!queues[q].fence)return false;
                auto v=queues[q].fence->GetCompletedValue();
                if(v==UINT64_MAX || v<u.last[q])return false;
            }
        }
        return true;
    }
