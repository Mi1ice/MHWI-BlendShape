Id listGeneration(List* l){std::lock_guard lock(state_mutex);auto it=lists.find(l);return it==lists.end()?0:it->second.recording;}
HRESULT STDMETHODCALLTYPE closeList(List* l){
    auto g=listGeneration(l);auto r=Close::original(l)(l);
    for(auto& cell:sessions)if(auto s=cell.load()){s->pool.closed(l,g,r);if(auto why=s->pool.reason())stop(why);}
    return r;
}
void endList(List* l,Id g){for(auto& cell:sessions)if(auto s=cell.load())s->pool.ended(l,g,true);}
ID3D12Resource* recordDraw(List* l,UINT count,UINT instances,UINT start,INT base,UINT first,Addr callerFrame){
    auto call=std::exchange(nextDraw,{});auto native=Draw::original(l);
    D3D12_VERTEX_BUFFER_VIEW stock{},alternative{};D3D12_INDEX_BUFFER_VIEW indices{};Id recording{};
    Session* s{};ID3D12Resource* borrowed{};auto& t=call.t;b0::Group lease{};
    if(t.birth && (l!=call.list || callerFrame!=call.stack || instances!=1 || first ||
       count!=t.range.count || start!=t.range.first || base!=INT(t.range.base)))stop("native_draw_context");
    if(!t.birth && !halted && sessions[0].load()){
        // Shared geometry without a source is never promoted to local ownership.
        std::lock_guard held(state_mutex);auto it=lists.find(l);
        if(it!=lists.end())for(auto& cell:sessions)if(auto a=cell.load()){
            auto view=mhwi::record_view(a->input->mesh.geometry,it->second.vertex,it->second.index,count,start,base);
            if(view && view->vb_resource==a->model.va){stop("unattributed_shared_geometry");break;}
        }
    }
    if(t.version && !halted && !d1_lineage::faulted)try{
        s=resolve(t);b0::require(s,"unresolved_ticket");
        auto n=natural(s->model.model);b0::require(n.load==s->id.load && n.ib==s->model.ib,"stale_model");
        {std::lock_guard held(state_mutex);refresh_equipment();
         const auto& cat=equipment_catalogue(s->target.first);
         // resolve() selected the group's frozen session. A successful author reload
         // changes future freezes; only the live wear/record must still match here.
         b0::require(cat.generation==s->id.wear && cat.snapshot.owner==s->id.unit &&
             cat.snapshot.model==n.model && cat.snapshot.source==n.vb && cat.snapshot.records==n.records &&
             s->target.second<cat.records.size() && cat.records[s->target.second]==s->input->mesh.geometry.record,"stale_wear_or_record");
         auto it=lists.find(l);b0::require(it!=lists.end(),"missing_list");auto& st=it->second;
         stock=st.vertex;indices=st.index;recording=st.recording;
         auto view=mhwi::record_view(s->input->mesh.geometry,stock,indices,count,start,base);
         b0::require(st.has_reset && recording && view && view->vb_resource==n.va && metadata<UINT>(st.pipeline,layoutTag)==1,"original_view_or_position_layout");
         auto entry=mesh_resources.find(view->ib_resource);
         auto proof=entry==mesh_resources.end()?nullptr:entry->second.lock();
         b0::require(proof && proof->ready() && proof->record_indices.contains(s->geometryId),"original_index_proof");
        }
        auto vb=s->jobs.borrow(member(t),l,recording,lease);
        auto va=vb->GetGPUVirtualAddress();b0::require(va,"missing_private_address");
        borrowed=vb;alternative=stock;alternative.BufferLocation=va+(stock.BufferLocation-n.va);
    }catch(const std::exception& e){stop(e.what());}
    if(alternative.BufferLocation)SetVertices::original(l)(l,0,1,&alternative);
    if(t.birth && verbose){
        char label[112];auto length=sprintf_s(label,"MHWI group=%llu birth=%llu frozen=%llu bound=%d",t.generation,t.birth,t.version,int(alternative.BufferLocation!=0));
        if(length>0)l->SetMarker(1,label,static_cast<UINT>(length));
    }
    native(l,count,instances,start,base,first);
    if(alternative.BufferLocation){
        SetVertices::original(l)(l,0,1,&stock);++draws;
        try{s->jobs.recorded(member(t),l,recording);}catch(const std::exception& e){stop(e.what());}
    }else if(t.birth)++nativeTickets;
    if(t.birth){
        trace("draw group=%llu slot=%u birth=%llu unit=%llx frozen=%llu rec=%llu vb=%llx changed=%u occupancy=%llu",
            t.generation,t.slot,t.birth,t.unit,t.version,recording,alternative.BufferLocation,unsigned(alternative.BufferLocation!=0),lease.key.occupancy);
        d1_lineage::api_complete(t.birth);
    }
    return borrowed; // Non-owning; valid only under this list generation's lease.
}
__declspec(noinline) void STDMETHODCALLTYPE actual(List* l,UINT count,UINT instances,UINT start,INT base,UINT first){
    recordDraw(l,count,instances,start,base,first,Addr(_AddressOfReturnAddress())+sizeof(void*));
}
void STDMETHODCALLTYPE execute(Queue* q,UINT count,ID3D12CommandList*const* batch){
    struct IndexProof {mhwi::MeshUpload copy;Id epoch;std::shared_ptr<mhwi::VerifiedMeshStream> checked;};
    std::vector<IndexProof> copies;
    try {
    {std::lock_guard held(state_mutex);
     for(UINT i=0;i<count;++i){auto it=lists.find(batch[i]);if(it==lists.end())continue;
         for(auto& copy:it->second.mesh_uploads){
             auto& p=*copy.proof;p.completion.Reset();
             if(p.pendingIndex)p.ambiguousIndex=true;
             p.pendingIndex=true;copies.push_back({copy,++p.generation,std::make_shared<mhwi::VerifiedMeshStream>()});
         }
     }}
    for(auto& x:copies){auto tmp=x.copy;tmp.proof=x.checked;mhwi::verify_record_copy(tmp);}
    }catch(...){stop("index_receipt_incomplete");}
    std::array<b1::Flight,maxTargets> flights{};
    try{for(size_t i=0;i<sessions.size();++i)if(auto s=sessions[i].load())flights[i]=s->pool.before(q,count,batch);}
    catch(...){stop("submission_receipt_incomplete");}
    Submit::original(q)(q,count,batch);
    for(size_t i=0;i<sessions.size();++i)if(flights[i].active){
        auto& pool=sessions[i].load()->pool;auto point=pool.after(flights[i]);
        trace("execute queue=%p session=%zu submission=%llu domain=%u obligation=%llu",q,i,flights[i].serial,point.queue,point.value);
        if(auto why=pool.reason())stop(why);
    }
    if(!copies.empty()){
        ComPtr<ID3D12Device>d;ComPtr<ID3D12Fence>f;
        if(FAILED(q->GetDevice(IID_PPV_ARGS(&d))) || FAILED(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&f))) ||
           FAILED(q->Signal(f.Get(),1)))f.Reset();
        std::lock_guard held(state_mutex);for(auto& x:copies){
            auto& p=*x.copy.proof;if(p.generation!=x.epoch)continue;
            p.pendingIndex=false;if(!p.ambiguousIndex){p.record_indices=std::move(x.checked->record_indices);p.completion=f;}
        }
    }
}
