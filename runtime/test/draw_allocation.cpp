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
void STDMETHODCALLTYPE observing_submit(Queue* q, UINT n, ID3D12CommandList* const* lists_in) {
    real_submit(q,n,lists_in);
    if (std::find(lists_in,lists_in+n,tracked_list)!=lists_in+n) {
        ++tracked_forwards;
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
    Submit::originals.erase(Submit::table(queue.Get()));
}
