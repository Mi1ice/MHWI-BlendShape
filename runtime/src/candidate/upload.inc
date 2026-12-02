    struct Upload {
        Group pin{};
        Catalog::Snapshot snapshot{};
        Buffer target{};
    };
    template<class Guard> Upload reserveWrite(Ticket t, Guard allowed) {
        std::lock_guard held(m);
        ++reservations;
        auto p=progress();
        refresh(p);
        auto snap=catalog.resolve(t);
        auto g=std::find_if(groups.begin(),groups.end(),[](auto& x){return !x.id;});
        require(g!=groups.end(),"group_capacity");
        unsigned i=0;
        while(i<slotCount && slots[i].content!=t.serial)++i;
        bool miss=i==slotCount;
        if(miss){
            for(unsigned n=0;n<slotCount;++n){
                auto k=(cursor+n)%slotCount;
                if((slots[k].phase==Phase::empty || slots[k].phase==Phase::reusable) && allowed(k,slots[k].occupancy)){i=k;break;}
            }
            require(i<slotCount,"pool_capacity");
            require(!writer.id && stagingUse<=p[0],"writer_busy");
            auto& s=slots[i];
            log("before_write",i,s.occupancy,s.content,s.groups,s.lists,s.transfers,s.last[0],p[0],s.last[1],p[1]);
            advance(s.occupancy);s.content=t.serial;s.last={};s.upload=0;s.phase=Phase::writing;
        }else require(!writer.id || writer.key.slot!=i,"writer_busy");
        ++slots[i].groups;++groupsIssued;
        *g={advance(nextGroup),t,{i,slots[i].occupancy}};
        if(miss){
            writer=*g;
            log("write_begin",g->id,i,g->key.occupancy,t.serial);
            return {*g,snap,slots[i].vb};
        }
        log("reserve",g->id,i,g->key.occupancy,t.serial);
        return {*g};
    }
    // Session owns allocator/list/staging for its lifetime. writer pins their
    // sole use, including any interval after Execute but before Signal returns.
    Id submitWrite(const Upload& op){
        hr(uploadAlloc->Reset(),"upload_allocator_reset");
        hr(uploadList->Reset(uploadAlloc.Get(),nullptr),"upload_list_reset");
        D3D12_RANGE empty{},written{0,byteSize};void* dst{};
        hr(staging->Map(0,&empty,&dst),"upload_map");
        bool filled=op.snapshot.input->fill(op.snapshot.weights,static_cast<unsigned char*>(dst));
        staging->Unmap(0,&written);require(filled,"input_generation_failed");
        uploadList->CopyBufferRegion(op.target.Get(),0,staging.Get(),0,byteSize);
        hr(uploadList->Close(),"upload_close");
        return queues[0].submitUpload(uploadList.Get());
    }
    void commitWrite(Group id,Id point){
        std::lock_guard held(m);
        require(id.id && writer==id && point && point!=UINT64_MAX,"stale_write_receipt");
        auto& s=slots.at(id.key.slot);
        require(s.occupancy==id.key.occupancy && s.content==id.ticket.serial && s.groups,"write_identity");
        stagingUse=s.upload=s.last[0]=point;s.phase=Phase::uploading;
        cursor=(id.key.slot+1)%slotCount;++writes;if(s.occupancy>1)++rewrites;
        log("upload",id.key.slot,s.occupancy,s.content,point);
        log("reserve",id.id,id.key.slot,s.occupancy,s.content);
        writer={};
    }
