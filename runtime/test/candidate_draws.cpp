// WARP supplies actual lists, IA, stream output, queues and fences. Only the
// game-owned wear/production/worker receipts are supplied by the fixture.
#include <functional>
#include <thread>
static std::function<void()> insideUpload;
static bool checkedUpload(){if(insideUpload)insideUpload();return false;}
#define EXP086_UPLOAD_RESULT_LOST checkedUpload
#define MHWI_RENDER_CANDIDATE
#define main legacy_fixture_main
#include "equipment_draws.cpp"
#undef main
namespace test {
using namespace fixture;
using namespace route::d1_lineage;
std::map<DrawTarget,size_t> selectedKeys;
ID3D12Resource* bound{};
Ticket current{};
uint64_t births{};
void invoke(List* l,UINT n,UINT start,INT base){
    constexpr uintptr_t frameCookie=0x5566;
    route::nextDraw={current,l,frameCookie};
    bound=route::recordDraw(l,n,1,start,base,0,frameCookie);
}
void require(bool ok,const char* why){if(!ok){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
void wait(Queue* q){
    ComPtr<ID3D12Fence> fence;require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"fence");
    require(SUCCEEDED(q->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,nullptr)) && fence->GetCompletedValue()==1,"queue completion");
}
struct Round {uint64_t gen;std::vector<Ticket> tickets;std::vector<std::vector<float>> wanted;};
Round freezeRound(const std::vector<Target>& ts,uint64_t gen,std::vector<std::vector<float>> wanted){
    Round round{gen,{},std::move(wanted)};
    route::freeze(0x12,gen,unsigned(gen%2));
    require(!route::halted,"freeze");
    for(const auto& t:ts){
        const auto& cat=equipment_catalogue(t.id.first);
        auto record=cat.snapshot.records+80ull*t.g.record;
        const auto& choices=route::groups[gen%route::groups.size()].entries;
        auto found=std::find_if(choices.begin(),choices.end(),[&](const auto& c){return c.unit==cat.snapshot.owner && c.record==record;});
        require(found!=choices.end(),"production mapping");
        Ticket v{};v.selection=v.birth=++test::births;v.generation=gen;v.slot=unsigned(gen%2);
        v.unit=found->unit;v.outer=found->outer;v.record=record;v.version=found->content;v.prepare=gen;v.publication=gen;
        v.range={t.g.indices,t.g.first_index,t.g.vertices_before,t.g.stride,t.g.stream_offset};
        const auto& weights=round.wanted.at(round.tickets.size());
        require(bool(v.version)==std::any_of(weights.begin(),weights.end(),[](float w){return w!=0;}),"frozen weight");
        on_publish(0x12,gen,v);round.tickets.push_back(v);
        if(found->session){auto& pool=found->session->pool;auto end=GetTickCount64()+5000;
            for(;;){auto s=pool.closeout();if(s.uploadLast!=UINT64_MAX && s.uploadDone!=UINT64_MAX && s.uploadDone>=s.uploadLast)break;
                require(GetTickCount64()<end,"private upload");Sleep(1);}}
    }
    route::decideKnown(route::groups[gen%route::groups.size()]);
    on_ready(0x12,gen,gen,1,round.tickets);require(!route::halted,"prepare");return round;
}
Round prepareRound(const std::vector<Target>& ts,uint64_t gen,float weight){
    std::vector<std::vector<float>> wanted;
    for(auto& t:ts){std::vector<float> values(t.key_count);for(size_t k=0;k<values.size();++k)values[k]=weight/(k+1);if(selectedKeys.contains(t.id)){std::fill(values.begin(),values.end(),0.f);values.at(selectedKeys.at(t.id))=weight;}wanted.push_back(values);}
    write(ts,wanted);return freezeRound(ts,gen,std::move(wanted));
}
void render(const std::vector<Target>& ts,const Round& r,Queue* second,const std::function<void(size_t)>& beforeMember={}){
    Commands cmd;std::vector<Result> results;std::vector<std::pair<ComPtr<ID3D12Resource>,b0::Bytes>> full;
    for(size_t i=0;i<ts.size();++i){
        if(beforeMember)beforeMember(i);
        const auto& t=ts[i];current=r.tickets[i];
        auto before=route::draws.load();
        results.push_back(record(cmd,t,mhwi::EquipmentDrawPass::depth,r.wanted[i],false,false,true,invoke));
        require(route::draws.load()==before+bool(current.version) && !route::halted,"actual private draw");
        if(bound){
            auto& m=*t.model;auto& g=t.g;
            auto rb=buffer(g.vb_bytes,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
            cmd.list->CopyBufferRegion(rb.Get(),0,bound,0,g.vb_bytes);
            b0::Bytes reference(m.raw.data()+m.vb_offset,m.raw.data()+m.vb_offset+g.vb_bytes);
            std::vector<size_t> keys;for(size_t k=0;k<t.key_count;++k)if(r.wanted[i][k])keys.push_back(k);
            for(unsigned v=0;v<g.vertices;++v){
                std::array<float,3> delta{};
                for(unsigned axis=0;axis<3;++axis)for(auto k:keys)
                    delta[axis]+=r.wanted[i][k]*t.reference[(k*g.vertices+v)*3+axis];
                if(delta!=std::array<float,3>{})for(unsigned axis=0;axis<3;++axis){
                    auto at=reference.data()+g.vertex_data_offset_bytes+v*g.stride+4*axis;
                    auto result=field<float>(at)+delta[axis];std::memcpy(at,&result,4);
                }
            }
            full.emplace_back(rb,std::move(reference));
        }
        // The adjacent original draw uses the previous IA slot without setting it.
        current.birth=++test::births;current.version=0;current.unit+=0x1000000;
        results.push_back(record(cmd,t,mhwi::EquipmentDrawPass::color,std::vector<float>(t.key_count),true,false,true,invoke,true));
    }
    on_return(r.gen,r.gen,0);on_end(r.gen,r.gen);
    require(SUCCEEDED(route::closeList(cmd.list.Get())),"native close");
    ID3D12CommandList* batch[]={cmd.list.Get()};
    route::execute(queue.Get(),1,batch);wait(queue.Get());for(auto& result:results)result.check();
    route::execute(second,1,batch);wait(second);for(auto& result:results)result.check();
    for(auto& [rb,expected]:full){void* bytes{};require(SUCCEEDED(rb->Map(0,nullptr,&bytes)),"readback mapping");
        if(std::memcmp(bytes,expected.data(),expected.size())){
            auto mismatch=std::mismatch(expected.begin(),expected.end(),(unsigned char*)bytes);
            auto pos=mismatch.first-expected.begin();
            std::cerr<<"group "<<r.gen<<" offset "<<pos<<" expected "<<unsigned(*mismatch.first)<<" actual "<<unsigned(*mismatch.second)<<"\n";
            require(false,"full private VB independent reference");
        }rb->Unmap(0,nullptr);}
    require(!route::halted,"native repeated execute");
    for(auto& v:r.tickets)if(v.version){auto a=route::resolve(v)->pool.closeout();
        require(a.work==unsigned(r.gen==1) && a.recordings==1 && !a.complete && a.last[0] && a.last[1] && a.done[0]>=a.last[0] && a.done[1]>=a.last[1],"closed lease vs two completed queues");}
    require(SUCCEEDED(cmd.allocator->Reset()) && SUCCEEDED(reset(cmd.list.Get(),cmd.allocator.Get(),nullptr)),"successful reset");
    require(SUCCEEDED(route::closeList(cmd.list.Get())),"empty close");
}
void reloadRound(const Target& target,const fs::path& shape,Queue* second,bool afterFirst){
    const auto [part,mesh]=target.id;
    require(target.key_count==2,"reload fixture keys");
    MHWI_EquipmentInfo info{};require(MHWI_EquipmentAt(part,&info),"initial handle");
    const auto handle=info.generation,wear=MHWI_EquipmentWear(handle);
    const std::vector<float> oldWeights{.25f,.5f},newWeights{.75f,.5f};
    MHWI_EquipmentWrite initial[]={{handle,mesh,0,oldWeights[0]},{handle,mesh,1,oldWeights[1]}};
    require(MHWI_SetEquipmentKeys(initial,2,nullptr)==MHWI_GROUP_ACCEPTED,"initial public weights");
    std::vector<Target> oldTargets{target,target},newTargets{target};
    std::ifstream ref(shape.parent_path()/"next.f32",std::ios::binary);
    auto& values=newTargets.front().reference;
    require(bool(ref.read(reinterpret_cast<char*>(values.data()),values.size()*sizeof(float))),"new independent reference");
    auto old=freezeRound(oldTargets,11,{oldWeights,oldWeights});
    auto oldSession=route::resolve(old.tickets.front());Round next{};
    render(oldTargets,old,second,[&](size_t i){
        if(i!=size_t(afterFirst))return;
        fs::copy_file(shape.parent_path()/"next.fixture",shape,fs::copy_options::overwrite_existing);
        require(MHWI_ReloadEquipmentPreviewChecked(handle,mesh)==MHWI_PREVIEW_LOADED,"public reload");
        std::cout<<"public reload succeeded after "<<i<<" old members\n"<<std::flush;
        require(MHWI_EquipmentAt(part,&info) && info.generation!=handle && MHWI_EquipmentWear(info.generation)==wear,"refresh selection");
        for(unsigned k=0;k<2;++k){float retained{};
            require(MHWI_GetEquipmentKeyWeight(info.generation,mesh,k,&retained) && retained==oldWeights[k],"retained weight");}
        require(MHWI_SetEquipmentKey(info.generation,mesh,0,newWeights[0]),"fresh public weight");
        next=freezeRound(newTargets,12,{newWeights});
        auto fresh=route::resolve(next.tickets.front());
        require(oldSession && fresh && fresh!=oldSession && fresh->id.preview>oldSession->id.preview,"distinct frozen revisions");
    });
    render(newTargets,next,second);
    for(auto& cell:route::sessions)if(auto s=cell.load())require(s->pool.closeout().complete && !s->pool.reason(),"final reload leases");
    require(route::accepting() && route::draws==3,"reload continuity");
    std::cout<<"PASS reload old_members=2 next_members=1 inherited_stock=3 queues=2 full_vb=3 final_complete=1\n";
}
}
int main(int argc,char** argv){
    using namespace test;
    require(argc>=3,"use fixture root and one or more .mhwishape paths");
    route::reuseEnabled=true;setup_device(false);fs::path root=argv[1];std::vector<Target> targets;
    for(int i=2;i<argc;++i){auto t=load_target(root,argv[i]);size_t key{};
        std::ifstream chosen(fs::path(argv[i]).replace_extension(".active-key"));if(chosen>>key)selectedKeys[t.id]=key;
        targets.push_back(std::move(t));}
    ComPtr<Queue> second;D3D12_COMMAND_QUEUE_DESC desc{};
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&second))),"second queue");
    uint64_t serial=0;
    for(auto& [path,m]:fixture::models){
        auto size=field<uint64_t>(m.raw.data()+24);auto ibSize=uint64_t(field<uint32_t>(m.raw.data()+16))*2;
        m.vb.upload(m.raw.data()+m.vb_offset,size);m.ib.upload(m.raw.data()+m.ib_offset,ibSize);
        route::Natural n{};n.load=++serial;n.model=0x10000+n.load;n.records=(uintptr_t)m.raw.data()+field<uint64_t>(m.raw.data()+72);
        n.count=field<uint16_t>(m.raw.data()+8);n.vb=0x20000+n.load;n.ib=0x30000+n.load;n.stock=m.vb.resource;n.va=n.stock->GetGPUVirtualAddress();
        n.ibBytes=ibSize;n.bytes=std::make_shared<b0::Bytes>(m.raw.data()+m.vb_offset,m.raw.data()+m.vb_offset+size);
        route::models.emplace(n.model,n);
        for(auto& t:targets)if(t.model==&m){
            auto& cat=t.id.first?attachments[t.id.first-1]:catalogue;
            cat.snapshot.model=n.model;cat.snapshot.records=n.records;cat.snapshot.count=n.count;cat.snapshot.source=n.vb;
        }
    }
    if(const char* timing=std::getenv("MHWI_WARP_RELOAD")){
        require(targets.size()==1,"one staged reload target");output=GetStdHandle(STD_ERROR_HANDLE);
        reloadRound(targets.front(),argv[2],second.Get(),std::string_view(timing)=="after-first");return 0;
    }
    auto old=prepareRound(targets,1,.25f),next=prepareRound(targets,2,.75f);
    render(targets,old,second.Get());render(targets,next,second.Get());
    for(unsigned i=3;i<=10;++i){auto r=prepareRound(targets,i,i==10?0.f:float(i)/16);render(targets,r,second.Get());}
    size_t active{},writes{},rewrites{};
    for(auto& cell:route::sessions)if(auto s=cell.load()){
        auto report=s->pool.closeout();require(report.complete && !s->pool.reason(),"final lease and queue evidence");
        ++active;writes+=report.writes;rewrites+=report.rewrites;
    }
    require(active==targets.size() && rewrites>=targets.size() && route::draws==9*targets.size(),"bounded reuse");
    if(std::getenv("MHWI_WARP_REENTRY")){
        require(targets.size()==1,"one target reentry fixture");auto round=prepareRound(targets,11,.6f);
        Commands leased,foreign;require(SUCCEEDED(route::closeList(foreign.list.Get())),"foreign list initially closed");
        current=round.tickets.front();auto v=record(leased,targets.front(),mhwi::EquipmentDrawPass::depth,round.wanted.front(),false,false,true,invoke);
        on_return(11,11,0);on_end(11,11);
        HANDLE enter=CreateEventW(nullptr,TRUE,FALSE,nullptr),done=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        std::atomic<unsigned> closes{},resets{},callbacks{};
        std::thread other([&]{require(WaitForSingleObject(enter,5000)==WAIT_OBJECT_0,"reentry start deadline");
            require(SUCCEEDED(route::closeList(leased.list.Get())),"concurrent native Close");++closes;SetEvent(done);});
        // The private queue has executed. Reenter with a different native list.
        insideUpload=[&]{++callbacks;SetEvent(enter);
            require(SUCCEEDED(reset(foreign.list.Get(),foreign.allocator.Get(),nullptr)),"foreign Reset");++resets;
            require(WaitForSingleObject(done,5000)==WAIT_OBJECT_0,"Close callback independent of uploading thread");};
        auto watcher=std::thread([&]{if(WaitForSingleObject(done,7000)!=WAIT_OBJECT_0)std::_Exit(3);});
        auto fresh=prepareRound(targets,12,.875f);insideUpload={};other.join();watcher.join();
        require(callbacks==1 && closes==1 && resets==1,"native receipts");
        ID3D12CommandList* batch[]{leased.list.Get()};route::execute(queue.Get(),1,batch);wait(queue.Get());v.check();
        require(SUCCEEDED(reset(leased.list.Get(),leased.allocator.Get(),nullptr)),"leased list reset");
        render(targets,fresh,second.Get());
        require(route::resolve(fresh.tickets.front())->pool.closeout().complete,"reentry custody");
        CloseHandle(enter);CloseHandle(done);
        std::cout<<"PASS candidate reentry: actual private Execute, injected foreign Reset, concurrent Close, both content readbacks and final obligations\n";return 0;
    }
    if(std::getenv("MHWI_WARP_MISSING")){
        require(targets.size()==1,"one target fault fixture");auto& t=targets.front();
        auto round=prepareRound(targets,11,.6f);Commands cmd;current=round.tickets.front();
        auto changed=record(cmd,t,mhwi::EquipmentDrawPass::depth,round.wanted.front(),false,false,true,invoke);
        require(test::bound && !route::halted,"committed first draw");
        current={};auto stock=record(cmd,t,mhwi::EquipmentDrawPass::color,std::vector<float>(t.key_count),false,false,true,invoke,true);
        require(!test::bound && route::halted && !route::accepting(),"mixed group halt");
        require(SUCCEEDED(route::closeList(cmd.list.Get())),"close mixed draw");
        ID3D12CommandList* batch[]={cmd.list.Get()};route::execute(queue.Get(),1,batch);wait(queue.Get());changed.check();stock.check();
        auto evidence=route::resolve(round.tickets.front())->pool.closeout();
        require(!evidence.complete && evidence.work && evidence.recordings,"preserve mixed group reservations");
        std::cout<<"PASS negative: actual mixed output detected; admission stopped; working reservation and recording retained\n";return 0;
    }
    std::cout<<"PASS candidate WARP targets="<<targets.size()<<" frozen_groups=10 nonzero_draws="<<route::draws
        <<" inherited_stock_draws="<<10*targets.size()<<" native_submissions=20 queues=2 writes="<<writes<<" rewrites="<<rewrites<<" final_complete=1\n";
}
