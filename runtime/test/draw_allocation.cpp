// Isolated WARP host for allocation failures in the production draw/submit callbacks.
#define MHWI_DRAW_ALLOCATION_TEST
#include "equipment_draws.cpp"

thread_local size_t fail_size{};
thread_local bool persistent{}, deny{}, fail_next{};
thread_local unsigned failures{};
thread_local size_t trace_position_bytes{}, actual_request{};
void* operator new(size_t bytes) {
    if (trace_position_bytes && bytes>=trace_position_bytes && bytes<=trace_position_bytes+64)
        actual_request=bytes;
    if (deny || fail_next || (fail_size && bytes==fail_size)) {
        deny=persistent;
        fail_size=0;
        fail_next=false;
        ++failures;
        throw std::bad_alloc{};
    }
    if (void* p=std::malloc(bytes ? bytes : 1)) return p;
    throw std::bad_alloc{};
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p,size_t) noexcept { std::free(p); }

Submit::Function real_submit{};
ID3D12CommandList* tracked_list{};
unsigned tracked_forwards{};
bool fail_after_real_submit{};
std::function<void()> before_feedback;
void STDMETHODCALLTYPE observing_submit(Queue* q, UINT n, ID3D12CommandList* const* lists_in) {
    real_submit(q,n,lists_in);
    if (std::find(lists_in,lists_in+n,tracked_list)!=lists_in+n) {
        ++tracked_forwards;
        if (before_feedback) before_feedback();
        if (fail_after_real_submit) fail_next=true;
    }
}
bool can_lease(unsigned wanted, UINT64 completed) {
    std::vector<std::shared_ptr<const unsigned>> leases;
    while (auto lease=shape_slots.acquire(completed)) {
        if (*lease==wanted) return true;
        leases.push_back(std::move(lease));
    }
    return false;
}


using namespace fixture;
using Pass=mhwi::EquipmentDrawPass;
std::vector<float> weights(const Target& t,float first) {
    std::vector<float> value(t.key_count);
    value[0]=first;
    return value;
}
Result forward(Commands& cmds,const Target& t,float expected,bool fail=false) {
    const auto prior=failures;
    auto result=record(cmds,t,Pass::forward,weights(t,expected),false,false,true,[&](List* list) {
        DrawPipeline meta{Pass::forward,mhwi::ShaderFamily::equipment_vertices,true,21u};
        assert(SUCCEEDED(pso->SetPrivateData(pipeline_tag,sizeof(meta),&meta)));
        set_pipeline(list,pso.Get());
        lists[list].model_parameter=21u;
        lists[list].parameter21=model_constants_base+256*t.id.first;
        if (fail) fail_size=t.key_count*sizeof(float);
    });
    deny=false;
    assert(!fail_size && failures-prior==unsigned(fail));
    return result;
}
void run_lists(Commands& cmd,bool close=true) {
    if (close) assert(SUCCEEDED(cmd.list->Close()));
    tracked_list=cmd.list.Get();
    tracked_forwards=0;
    ID3D12CommandList* batch_lists[]{tracked_list};
    submit(queue.Get(),1,batch_lists);
    assert(tracked_forwards==1);
    assert(SUCCEEDED(fence->SetEventOnCompletion(fence_value,nullptr)));
}
// Use two independent buffers. Only the arm (A) reloads. The body (B) can retain its sample.
void frame_sampling(const std::vector<Target>& targets) {
    // Run the production Present callback, substituting only the final display call.
    ComPtr<IDXGIFactory2> factory;
    ComPtr<IDXGISwapChain1> chain;
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = desc.Height = 16;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    assert(CreateDXGIFactory1(IID_PPV_ARGS(&factory))==S_OK);
    assert(factory->CreateSwapChainForComposition(queue.Get(),&desc,nullptr,&chain)==S_OK);
    observed_chain = chain.Get();
    Present::originals[Present::table(observed_chain)] = [](IDXGISwapChain*,UINT,UINT) -> HRESULT { return S_FALSE; };
    std::cout << std::unitbuf;
    const auto a = targets[1].id, b = targets[0].id;
    const auto& groups = equipment_weights.groups();
    const auto old = std::vector<std::vector<float>>{weights(targets[0],.25f), weights(targets[1],.5f)};
    const auto latest = std::vector<std::vector<float>>{weights(targets[0],.625f), weights(targets[1],.875f)};
    auto check_requests = [&] {
        float value{};
        for (size_t i=0; i<targets.size(); ++i) {
            const auto [part,mesh] = targets[i].id;
            assert(MHWI_GetEquipmentKeyWeight(equipment_selection(part),mesh,0,&value) && value==latest[i][0]);
        }
    };
    auto check_frame = [&](float x, float y) {
        const auto& left = frame_records().at(a);
        const auto& right = frame_records().at(b);
        assert(left.requested && right.requested && left.weights[0]==x && right.weights[0]==y);
        check_requests();
    };
    for (std::string_view mode : {"both","missing B","new VB","new IB","ambiguous A"}) {
        for (size_t i=0; i<targets.size(); ++i) write({targets[i]},{old[i]});
        assert(present(observed_chain,0,0)==S_FALSE);
        const auto selection = equipment_selection(a.first);
        const auto wear = MHWI_EquipmentWear(selection);
        const auto revision = frame_records().at(a).revision;
        write(targets,latest);
        batch(targets,old,mode=="missing B" ? 1 : 0,2);
        if (mode=="ambiguous A") batch(targets,old,1,2);
        assert(observed_targets.count(a) && observed_targets.count(b)==size_t(mode!="missing B"));
        assert(ambiguous_targets.count(a)==size_t(mode=="ambiguous A"));
        assert(MHWI_ReloadEquipmentPreviewChecked(selection,a.second)==MHWI_PREVIEW_LOADED);
        assert(!MHWI_EquipmentWear(selection) && MHWI_EquipmentWear(equipment_selection(a.first))==wear);
        assert(groups.at(a)==TargetSet({a,b}) && groups.at(b)==groups.at(a));
        assert(!frame_records().count(a) && frame_records().at(b).weights==old[0] && observed_targets.count(a));
        check_requests();
        auto& m = *targets[1].model;
        if (mode=="new VB") m.vb.upload(m.raw.data()+m.vb_offset,targets[1].g.vb_bytes);
        if (mode=="new IB") m.ib.upload(m.raw.data()+m.ib_offset,targets[1].g.ib_bytes);
        const auto& proof = observed_targets.at(a).mesh;
        assert(proof[0].current()==(mode!="new VB") && proof[1].current()==(mode!="new IB"));
        assert(present(observed_chain,0,0)==S_FALSE);
        assert(frame_records().at(a).revision==revision+1);
        const bool ready = mode=="both";
        check_frame(ready ? .875f : 0.f,ready ? .625f : .25f);
        assert(groups.empty()==ready);
        std::cout<<"PASS reload "<<mode<<" wear="<<wear<<" revision="<<revision+1<<" frame="<<frame
                 <<" requests=.875,.625 samples="<<frame_records().at(a).weights[0]<<","<<frame_records().at(b).weights[0]
                 <<" requested=1,1 groups="<<groups.size()<<"\n";
        if (!ready) {
            batch(targets,{old[0],weights(targets[1],0)},0,2);
            assert(present(observed_chain,0,0)==S_FALSE);
            check_frame(.875f,.625f);
            assert(groups.empty());
        }
        batch(targets,latest,0,2);
    }

    for (bool copy_values : {false,true}) {
        write(targets,latest);
        assert(observed_targets.size()==2 && groups.size()==2);
        const auto before = frame;
        const auto prior = failures;
        if (copy_values) fail_size = targets[1].key_count*sizeof(float);
        else fail_next = true;
        assert(present(observed_chain,0,0)==S_FALSE);
        assert(failures==prior+1 && !fail_next && !fail_size && frame==before+1);
        assert(!equipment_weights.samples(frame) && equipment_weights.samples(before)->empty());
        assert(observed_targets.empty() && ambiguous_targets.empty() && pending.empty());
        assert(groups.at(a)==TargetSet({a,b}) && groups.at(b)==groups.at(a));
        check_requests();
        assert(present(observed_chain,0,0)==S_FALSE);
        check_frame(0,0);
        batch(targets,{weights(targets[0],0),weights(targets[1],0)},0,2);
        assert(present(observed_chain,0,0)==S_FALSE);
        check_frame(.875f,.625f);
        assert(groups.empty());
        batch(targets,latest,0,2);
        std::cout<<"PASS frame OOM "<<(copy_values ? "sample copy" : "observation set")<<" frame="<<before+1
                 <<" forwarded, no samples, group retained, zero -> .875,.625 GPU verified\n";
    }
    Present::originals.erase(Present::table(observed_chain));
    observed_chain = nullptr;
}

void pending_reload(const Target& a,const Target& b) {
    next_frame();
    Commands cmd;
    auto native=record(cmd,a,Pass::depth,weights(a,0),false,false);
    const auto& depth=lists.at(cmd.list.Get()).candidates.at(0);
    assert(depth.weight && pending.at(depth.key).lock()==depth.weight);
    const auto handle=equipment_selection(a.id.first);
    assert(MHWI_ReloadEquipmentPreviewChecked(handle,a.id.second)==MHWI_PREVIEW_LOADED);
    assert(pending.at(depth.key).lock()==depth.weight && !frame_records().count(a.id));
    assert(fixture_resource(a.id).revision==depth.weight->revision+1);
    // Synthesize the collision at the pairing boundary. These two stock models have different IBs.
    auto collide=[&](Pass pass) {
        return record_weight(depth.key,pass,b.id,b.model->vb.proof,frame_records().at(b.id),
                             fixture_resource(b.id),size_t(b.g.index_base)*b.g.stride);
    };
    assert(!collide(Pass::color) && !pending.count(depth.key));
    auto fresh=collide(Pass::depth);
    assert(fresh && fresh->target==b.id && pending.at(depth.key).lock()==fresh);
    assert(collide(Pass::color)==fresh && !pending.count(depth.key));
    run_lists(cmd);
    native.check();
    assert(observed_targets.empty());
    std::cout<<"PASS P2-03 A pending retained, B color consumed and rejected, B retry paired, A GPU native\n";
}

void late_observation(const std::vector<Target>& targets) {
    const auto& a=targets[1];
    const auto& b=targets[0];
    const std::vector<std::vector<float>> latest{weights(b,.625f),weights(a,.875f)};
    for (std::string_view mode : {"reload","VB","IB","duplicate","rewear"}) {
        write({a},{weights(a,.5f)});
        write({b},{weights(b,.25f)});
        next_frame();
        const auto wear=frame_records().at(a.id).wear;
        write(targets,latest);
        batch(targets,{weights(b,.25f),weights(a,.5f)},0,mode=="duplicate" ? 2 : 1);
        Commands cmd;
        auto applied=forward(cmd,a,.5f);
        before_feedback=[&] {
            if (mode=="rewear") {
                {
                    std::lock_guard lock(state_mutex);
                    const auto& slot=equipment_catalogue(a.id.first);
                    SlotChange next{slot.snapshot,slot.records};
                    revoke_wear(a.id.first);
                    publish_wear(a.id.first,next,prepare_wear(a.id.first,wear+1,next));
                }
                // Even a new group at the same coordinates must not accept the late observation.
                write(targets,latest);
            } else {
                assert(MHWI_ReloadEquipmentPreviewChecked(equipment_selection(a.id.first),a.id.second)==MHWI_PREVIEW_LOADED);
            }
            std::lock_guard lock(state_mutex);
            assert(!frame_records().count(a.id) && observed_targets.count(a.id)==size_t(mode=="duplicate"));
            // Model the generation change only. Real VB/IB copies are covered separately.
            if (mode=="VB") ++a.model->vb.proof->generation;
            if (mode=="IB") ++a.model->ib.proof->generation;
        };
        run_lists(cmd);
        before_feedback={};
        applied.check();
        const auto& proof=observed_targets.at(a.id);
        assert(proof.wear==wear && (equipment_catalogue(a.id.first).generation!=wear)==(mode=="rewear"));
        assert(proof.mesh[0].current()==(mode!="VB") && proof.mesh[1].current()==(mode!="IB"));
        assert(ambiguous_targets.count(a.id)==size_t(mode=="duplicate"));
        next_frame();
        const bool ready=mode=="reload";
        const auto& left=frame_records().at(a.id);
        const auto& right=frame_records().at(b.id);
        assert(left.requested && right.requested && left.weights[0]==(ready ? .875f : 0.f));
        assert(right.weights[0]==(ready ? .625f : .25f) && equipment_weights.groups().size()==(ready ? 0u : 2u));
        std::cout<<"PASS late "<<mode<<" submitted=.5 samples="<<left.weights[0]<<","<<right.weights[0]
                 <<" groups="<<equipment_weights.groups().size()<<"\n";
        batch(targets,{right.weights,left.weights},0,2);
        next_frame();
        assert(equipment_weights.groups().empty() && frame_records().at(a.id).weights==latest[1] &&
               frame_records().at(b.id).weights==latest[0]);
    }
}

void resubmit_reload(const Target& a) {
    Commands cmd;
    auto result=forward(cmd,a,.875f);
    const unsigned slot=*lists.at(cmd.list.Get()).candidates.front().weight->slot;
    const auto before=fence_value;
    run_lists(cmd);
    result.check();
    assert(fence_value==before+1 && !can_lease(slot,fence->GetCompletedValue()));
    assert(MHWI_ReloadEquipmentPreviewChecked(equipment_selection(a.id.first),a.id.second)==MHWI_PREVIEW_LOADED);
    result.expected=weights(a,0);
    run_lists(cmd,false);
    result.check();
    assert(fence_value==before+2 && !can_lease(slot,fence->GetCompletedValue()));
    next_frame();
    assert(frame_records().at(a.id).weights[0]==.875f);
    ComPtr<ID3D12Fence> block;
    assert(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&block))));
    assert(SUCCEEDED(queue->Wait(block.Get(),1)));
    tracked_forwards=0;
    submit(queue.Get(),1,&tracked_list);
    assert(tracked_forwards==1 && fence_value==before+3 && observed_targets.empty());
    ComPtr<ID3D12CommandAllocator> fresh;
    assert(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&fresh))));
    assert(SUCCEEDED(reset(cmd.list.Get(),fresh.Get(),nullptr)) && SUCCEEDED(cmd.list->Close()));
    // A lower retirement value must never roll back the last submission.
    shape_slots.submitted(slot,before+2);
    assert(fence->GetCompletedValue()==before+2 && !can_lease(slot,before+2));
    assert(SUCCEEDED(block->Signal(1)) && SUCCEEDED(fence->SetEventOnCompletion(before+3,nullptr)));
    result.check();
    assert(can_lease(slot,before+3));
    std::cout<<"PASS old list GPU=.875,0,0 retire="<<before+1<<","<<before+2<<","<<before+3
             <<" blocked by recording then fence, reusable after both\n";
}

// Only this isolated WARP process intercepts Signal. Leave a separate drain fence usable.
using QueueSignal=Method<14,HRESULT,Queue,ID3D12Fence*,UINT64>;
HRESULT STDMETHODCALLTYPE fail_retirement(Queue* q, ID3D12Fence* done, UINT64 value) {
    return done==fence.Get() ? E_FAIL : QueueSignal::original(q)(q,done,value);
}
void submission_interleavings(const std::vector<Target>& targets) {
    const auto& a=targets[1];
    pending_reload(a,targets[0]);
    late_observation(targets);
    resubmit_reload(a);
    {
        Commands cmd;
        auto native=forward(cmd,a,0);
        assert(lists.at(cmd.list.Get()).candidates.front().weight);
        auto saved=controls;
        for (auto& c : controls) c.last_submission=UINT64_MAX;
        run_lists(cmd);
        controls=saved;
        native.check();
        assert(observed_targets.empty() && runtime_ready.load());
        std::cout<<"PASS unavailable controls GPU native, no observation\n";
    }
    Commands cmd;
    auto result=forward(cmd,a,.875f);
    const auto slot=*lists.at(cmd.list.Get()).candidates.front().weight->slot;
    const auto before=fence_value;
    assert(QueueSignal::install(queue.Get(),fail_retirement));
    cmd.execute();
    assert(replace(&QueueSignal::table(queue.Get())[14],reinterpret_cast<void*>(QueueSignal::original(queue.Get()))));
    result.check();
    assert(!runtime_ready.load() && !can_submit_weights && fence_value==before && observed_targets.empty());
    assert(controls.front().last_submission==UINT64_MAX);
    assert(SUCCEEDED(reset(cmd.list.Get(),cmd.allocator.Get(),nullptr)));
    assert(!can_lease(slot,UINT64_MAX-1) && !shape_slots.acquire(UINT64_MAX));
    std::cout<<"PASS failed retirement signal disables execution and pins control and geometry\n";
}

int main(int argc,char** argv) {
    assert(argc==5);
    setup_device(false);
    std::vector<Target> targets{load_target(argv[1],argv[2]),load_target(argv[3],argv[4],1)};
    for (auto& t : targets) {
        auto& m=*t.model;
        m.vb.upload(m.raw.data()+m.vb_offset,field<uint64_t>(m.raw.data()+24));
        m.ib.upload(m.raw.data()+m.ib_offset,field<uint32_t>(m.raw.data()+16)*2);
    }
    auto& t=targets.front();
    auto& other=targets.back();
    next_frame();
    batch(targets,{weights(t,0),weights(other,0)},0,2);
    assert(target_queue==queue && predicates_ready);
    for (auto& target : targets)
        assert(MHWI_SetEquipmentKey(equipment_selection(target.id.first),target.id.second,0,1));
    next_frame();
    real_submit=Submit::original(queue.Get());
    Submit::originals[Submit::table(queue.Get())]=observing_submit;
    for (bool lasting : {false,true}) {
        persistent=lasting;
        for (unsigned fail_at : {0u,1u,2u}) {
            Commands commands;
            auto first=forward(commands,t,0,fail_at==1);
            auto second=forward(commands,t,0,fail_at==2);
            auto independent=forward(commands,other,fail_at ? 0.f : 1.f);
            assert(lists.at(commands.list.Get()).incomplete_candidates==bool(fail_at));
            run_lists(commands);
            first.check(); second.check(); independent.check();
            run_lists(commands,false);
            first.check(); second.check(); independent.check();
            assert(SUCCEEDED(commands.allocator->Reset()));
            assert(SUCCEEDED(reset(commands.list.Get(),commands.allocator.Get(),nullptr)));
            assert(!lists.at(commands.list.Get()).incomplete_candidates);
            auto single=forward(commands,t,1);
            run_lists(commands); single.check();
            std::cout<<"PASS duplicate forward fault="<<fail_at<<" persistent="<<lasting
                     <<" GPU=0,0 independent="<<(fail_at ? 0 : 1)<<" resubmit same, reset GPU=1\n";
        }
        {
            Commands missing, paired;
            auto lost=forward(missing,t,0,true);
            clear(missing.list.Get(),nullptr);
            lose_history(missing.list.Get(),false);
            assert(lists.at(missing.list.Get()).candidates.empty() && lists.at(missing.list.Get()).incomplete_candidates);
            auto sibling=forward(paired,t,0);
            assert(SUCCEEDED(missing.list->Close()) && SUCCEEDED(paired.list->Close()));
            ID3D12CommandList* recorded[]{missing.list.Get(),paired.list.Get()};
            const auto before=fence_value;
            tracked_forwards=0; tracked_list=paired.list.Get();
            submit(queue.Get(),2,recorded);
            assert(tracked_forwards==1 && fence_value==before+1);
            assert(SUCCEEDED(fence->SetEventOnCompletion(fence_value,nullptr)));
            lost.check(); sibling.check();
            std::cout<<"PASS incomplete recording across ClearState/history loss and second list; GPU=0,0\n";
        }
        for (bool late : {false,true}) {
            Commands cmd;
            auto result=forward(cmd,t,late ? 1.f : 0.f);
            const auto slot=*lists.at(cmd.list.Get()).candidates.front().weight->slot;
            assert(SUCCEEDED(cmd.list->Close()));
            ComPtr<ID3D12Fence> block;
            assert(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&block))));
            assert(SUCCEEDED(queue->Wait(block.Get(),1)));
            tracked_list=cmd.list.Get(); tracked_forwards=0;
            ID3D12CommandList* recorded[]{tracked_list};
            lost_observations=false; observed_targets.clear();
            const auto before=fence_value;
            const auto failure_count=failures;
            if (late) fail_after_real_submit=true;
            else fail_size=sizeof(Candidate);
            submit(queue.Get(),1,recorded);
            deny=false; fail_after_real_submit=false;
            assert(!fail_size && !fail_next && failures>failure_count && tracked_forwards==1);
            assert(lost_observations && observed_targets.empty() && fence_value==before+1);
            lists.erase(cmd.list.Get());
            assert(fence->GetCompletedValue()<fence_value && !can_lease(slot,fence->GetCompletedValue()));
            assert(SUCCEEDED(block->Signal(1)) && SUCCEEDED(fence->SetEventOnCompletion(fence_value,nullptr)));
            assert(can_lease(slot,fence->GetCompletedValue()));
            result.check();
            std::cout<<"PASS submit "<<(late?"after":"before")<<" persistent="<<lasting
                     <<" Candidate="<<sizeof(Candidate)<<" forwards=1 GPU="<<late<<" fence="<<before<<"->"<<fence_value
                     <<" lease released after GPU\n";
            Commands recovery;
            auto clean=forward(recovery,t,1);
            run_lists(recovery); clean.check();
        }
    }
    // Discover the release STL's actual request, including large-allocation alignment.
    auto& model=*t.model;
    const auto size=field<uint64_t>(model.raw.data()+24);
    persistent=false;
    trace_position_bytes=size_t(t.g.vertices)*12;
    model.vb.upload(model.raw.data()+model.vb_offset,size);
    trace_position_bytes=0;
    assert(actual_request && model.vb.proof->ready());
    mhwi::MeshBinding old{model.vb.proof,model.vb.proof->generation};
    fail_size=actual_request;
    const auto prior=failures;
    model.vb.upload(model.raw.data()+model.vb_offset,size);
    assert(!fail_size && failures==prior+1 && !old.current());
    assert(model.vb.proof->record_vertices.empty() && !model.vb.proof->ready());
    model.vb.upload(model.raw.data()+model.vb_offset,size);
    assert(model.vb.proof->ready() && !old.current());
    std::cout<<"PASS upload verification: payload="<<size_t(t.g.vertices)*12
             <<" operator new="<<actual_request<<" old proof invalid until subsequent upload\n";
    frame_sampling(targets);
    submission_interleavings(targets);
    Submit::originals.erase(Submit::table(queue.Get()));
}
