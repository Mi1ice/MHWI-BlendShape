// Build 15539686. All ownership outside the renderer is process-local.
namespace route {
using Addr=uintptr_t;
using Id=b0::Id;
Addr game{};
std::atomic<bool> halted{}, finishing{};
std::atomic<uint64_t> draws{}, nativeTickets{}, selection{}, generationSeen{};
std::atomic<bool> verbose{}, reuseEnabled{};
template<class... A> void trace(const char* fmt,A... args) {
    if(!verbose)return;
    char s[1024];_snprintf_s(s,sizeof(s),_TRUNCATE,fmt,args...);log("%.465s\n",s);
}
void stop(const char* why){if(!halted.exchange(true))log("candidate stopped reason=%.200s prior_changed=%llu possible_mixed=1\n",why,draws.load());}
template<class T> T field(Addr addr,size_t offset){T value{};std::memcpy(&value,reinterpret_cast<void*>(addr+offset),sizeof(value));return value;}
#include "startup_sites.inc"
#include "lineage.hpp"
struct Natural {Id load{};Addr model{},records{},vb{},ib{};uint64_t va{},ibBytes{};unsigned count{};
    ComPtr<ID3D12Resource> stock;std::shared_ptr<const b0::Bytes> bytes;};
std::map<Addr,Natural>& models=*new std::map<Addr,Natural>;
std::mutex modelLock;
Id nextLoad{};
thread_local PendingIndices pendingIndex;
void unload(SafetyHookContext& c){std::lock_guard lock(modelLock);models.erase(c.rbx);}
void load(SafetyHookContext& c){
    pendingIndex={};
    const Addr m=c.rdi;
    {std::lock_guard lock(modelLock);models.erase(m);}
    if(!m || !c.rbx || field<Addr>(m,0)!=game+0x3507a18)return;
    const auto path=reinterpret_cast<const char*>(m+12);if(strnlen_s(path,80)==80)return;
    auto name=mhwi::equipment::normalized_model_path(path);
    {std::lock_guard lock(state_mutex);auto it=installed_equipment.previews.lower_bound({name,0});
     if(it==installed_equipment.previews.end() || it->first.first!=name)return;}
    Natural n{};n.model=m;n.records=field<Addr>(m,0xc8);n.count=field<unsigned>(m,0xd0);
    const auto width=field<unsigned>(m,0x100);n.ibBytes=2ull*field<unsigned>(m,0xf0);
    n.vb=field<Addr>(m,0x110);
    if(!n.records || !n.count || n.count>65535 || !width || width>16*1024*1024 || !n.vb ||
       field<Addr>(n.vb,0)!=game+0x354d158 || field<unsigned>(n.vb,0x5c)!=width)return;
    auto back=field<Addr>(n.vb,0x60);if(!back || field<Addr>(back,0)!=game+0x3539948 || field<unsigned>(back,0x10)!=width)return;
    n.stock=field<ID3D12Resource*>(back,0x20);if(!n.stock || n.stock->GetDesc().Width!=width)return;
    n.va=n.stock->GetGPUVirtualAddress();if(!n.va)return;
    std::lock_guard lock(modelLock);
    size_t total=width;for(auto& [_,v]:models)total+=v.bytes->size();
    if(models.size()>=16 || total>64*1024*1024){stop("natural_model_capacity");return;}
    n.load=b0::advance(nextLoad);
    n.bytes=std::make_shared<b0::Bytes>((const unsigned char*)c.rbx,(const unsigned char*)c.rbx+width);
    pendingIndex={m,c.rbp,n.records,n.vb,n.load};models.emplace(m,std::move(n));
}
void indexStored(SafetyHookContext& c){
    auto p=std::exchange(pendingIndex,{});if(!p.load || c.rdi!=p.model)return;
    std::lock_guard lock(modelLock);auto it=models.find(p.model);if(it==models.end())return;
    auto ib=field<Addr>(p.model,0x108);
    if(p.matches(p.model,c.rbp,field<Addr>(p.model,0xc8),field<Addr>(p.model,0x110),it->second.load,ib,c.rax)){
        it->second.ib=ib;log("candidate natural load=%llu model=%llx vb=%llx ib=%llx\n",p.load,p.model,p.vertex,ib);
    }
}
Natural natural(Addr m){std::lock_guard lock(modelLock);auto it=models.find(m);return it==models.end()?Natural{}:it->second;}
bool physical(const Natural& n,const mhwi::equipment::Geometry& g){
    if(!n.ib || !n.bytes || g.record>=n.count || g.vb_bytes!=n.bytes->size() || g.ib_bytes!=n.ibBytes)return false;
    auto r=n.records+80ull*g.record;
    return (field<uint16_t>(r,8)&1) && field<uint16_t>(r,2)==g.vertices && field<unsigned char>(r,14)==g.stride &&
        field<unsigned>(r,16)==g.index_base && field<unsigned>(r,20)==g.stream_offset &&
        field<unsigned>(r,28)==g.first_index && field<unsigned>(r,32)==g.indices && field<unsigned>(r,36)==g.vertices_before;
}
std::ofstream sessionLog(Id load,Id wear,Id preview,DrawTarget target){
    if(!verbose)return {};
    wchar_t location[32768];const auto len=GetEnvironmentVariableW(L"MHWI_OBSERVER_LOG",location,32768);
    b0::require(len && len<32768,"missing_validation_log");
    auto path=std::filesystem::path(location);
    path+=L".pool-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(load)+L"-"+std::to_wstring(wear)+L"-"+
        std::to_wstring(preview)+L"-"+std::to_wstring(target.first)+L"-"+std::to_wstring(target.second);
    std::ofstream stream(path,std::ios::app);b0::require(stream.is_open(),"pool_log_not_writable");stream<<std::unitbuf;return stream;
}
struct Session {
    const b1::Pairing id;DrawTarget target; Natural model;size_t geometryId;
    const std::shared_ptr<const b0::Asset> input;
    std::ofstream events;
    b1::Adapter pool;live_work::Bridge jobs;
    Session(b1::Pairing p,DrawTarget k,Natural n,size_t index,std::shared_ptr<const b0::Asset> a,ID3D12Device* d):
        id(p),target(k),model(std::move(n)),geometryId(index),input(a),events(sessionLog(p.load,p.wear,p.preview,k)),pool(d,a,p,events.is_open()?&events:nullptr,&halted),jobs(pool){if(reuseEnabled)pool.enableCycle();}
};
constexpr unsigned maxTargets=16;
std::array<std::atomic<Session*>,maxTargets> sessions{};
struct Choice {Addr model{},unit{},record{},outer{};unsigned physical{};Id load{};Session* session{};Id content{};b0::Point upload{};};
struct GroupChoices {Id manager{},generation{};unsigned slot{};std::vector<Choice> entries;bool decided{},missing{};};
std::array<GroupChoices,8> groups;
std::mutex groupLock;
size_t bytesReserved{},hostBytesReserved{};
constexpr size_t authorBudget=512ull<<20;
size_t retainedBytes(const mhwi::equipment::Submesh& mesh,size_t base){
    size_t size=base+sizeof(mesh)+mesh.keys.size()*sizeof(mhwi::ShapeKeyData);
    for(auto& k:mesh.keys)size+=k.name.size()+k.by_vertex.size()*sizeof(std::array<float,3>);
    return size; // logical payload; allocator bookkeeping and the existing API catalogue are separate
}
std::atomic_flag freezing=ATOMIC_FLAG_INIT;
struct Snapshot {DrawTarget target;Natural n;b1::Publisher owner;size_t index;unsigned physical;std::vector<float> weights;
    std::shared_ptr<b0::Asset> newAsset;Session* session;};
Session* sessionFor(b1::Publisher p){
    for(auto& cell:sessions)if(auto s=cell.load();s && s->id.owns(p))return s;
    return nullptr;
}
void freeze(Addr manager,Id gen,unsigned slot){
    std::vector<Snapshot> targets;bool missing=false;size_t pendingBytes=hostBytesReserved;
    {std::lock_guard held(state_mutex);refresh_equipment();
     for(unsigned part=0;part<MHWI_EQUIPMENT_SLOTS;++part){
        auto& cat=equipment_catalogue(part);const auto& wear=cat.snapshot;
        if(!wear.player)continue;auto n=natural(wear.model);
        for(unsigned mesh=0;mesh<cat.records.size();++mesh){
            auto p=installed_equipment.find(cat,mesh,part);if(!p || cat.records[mesh]!=p->data.geometry.record)continue;
            if(!n.ib || n.vb!=wear.source || n.records!=wear.records || !physical(n,p->data.geometry)){
                missing|=std::any_of(p->weights.begin(),p->weights.end(),[](float v){return v!=0;});continue;
            }
            if(targets.size()>=maxTargets)throw std::runtime_error("concurrent_target_budget");
            auto r=n.records+80ull*cat.records[mesh];
            b1::Publisher owner{manager,gen,cat.generation,n.load,p->revision,wear.owner,r,slot};
            Snapshot t{{part,mesh},n,owner,p->record_draw,cat.records[mesh],p->weights,{},sessionFor(owner)};
            if(!t.session && std::any_of(t.weights.begin(),t.weights.end(),[](float v){return v!=0;})){
                auto bytes=retainedBytes(p->data,n.bytes->size());b0::require(bytes<=authorBudget-pendingBytes,"author_snapshot_byte_budget");
                pendingBytes+=bytes;t.newAsset=std::make_shared<b0::Asset>(b0::Asset{p->data,n.bytes});
            }
            targets.push_back(std::move(t));
        }
     }}
    GroupChoices result{manager,gen,slot,{},false,missing};
    for(auto& t:targets){
        if(std::any_of(result.entries.begin(),result.entries.end(),[&](const Choice& c){return c.unit==t.owner.unit && c.record==t.owner.record;}))throw std::runtime_error("ambiguous_owner_record");
        Choice ch{t.n.model,t.owner.unit,t.owner.record,t.n.vb,t.physical,t.n.load};
        if(std::any_of(t.weights.begin(),t.weights.end(),[](float v){return v!=0;})){
            if(!t.session){
                const auto& g=t.newAsset->mesh.geometry;
                std::vector<unsigned char> positions(size_t(g.vertices)*12);
                for(size_t i=0;i<g.vertices;++i)std::memcpy(positions.data()+i*12,t.n.bytes->data()+g.vertex_data_offset_bytes+i*g.stride,12);
                b0::require(mhwi::digest_matches(positions.data(),(ULONG)positions.size(),g.positions.c_str()),"position_digest");
                auto empty=std::find_if(sessions.begin(),sessions.end(),[](auto& s){return !s.load();});
                ComPtr<ID3D12Device> d;b0::hr(t.n.stock->GetDevice(IID_PPV_ARGS(&d)),"stock_device");
                auto desc=t.n.stock->GetDesc();desc.Flags=D3D12_RESOURCE_FLAG_NONE;desc.Alignment=0;
                const auto per=d->GetResourceAllocationInfo(0,1,&desc).SizeInBytes;
                constexpr size_t budget=256u<<20;
                b0::require(empty!=sessions.end() && per<=(budget-bytesReserved)/4,"session_or_byte_budget");
                auto p=t.owner;b1::Pairing id{p.manager,p.wear,p.load,p.revision,p.unit,p.record,{p.load,p.revision}};
                t.session=new Session(id,t.target,t.n,t.index,t.newAsset,d.Get());bytesReserved+=4*per;hostBytesReserved+=retainedBytes(t.newAsset->mesh,t.n.bytes->size());empty->store(t.session);
            }
            auto d=t.session->jobs.freeze(t.owner,t.session->id.asset,t.weights);
            ch.upload=t.session->pool.prefetch(d);ch.session=t.session;ch.content=d.content.serial;
        }
        result.entries.push_back(ch);
    }
    std::lock_guard held(groupLock);groups[gen%groups.size()]=std::move(result);
}
Addr previousManager{};Id previousGen{};unsigned previousSlot{};
void advance(SafetyHookContext& c){
    if(halted || finishing || !runtime_ready || !c.rbx || c.rbx!=field<Addr>(game,0x51c4480))return;
    if(freezing.test_and_set()){stop("overlapping_group_freeze");return;}
    struct Guard{~Guard(){freezing.clear();}} guard;
    try{
        auto gen=field<Id>(c.rbx,0x1f208);auto slot=field<unsigned>(c.rbx,0x1f200);
        if(!gen || slot>1 || field<unsigned char>(c.rbx,0x93)!=1){
            if(sessions[0].load())stop("unsupported_root_mode");previousGen=0;return;
        }
        if(previousGen && (previousManager!=c.rbx || gen!=previousGen+1 || slot!=(previousSlot^1))){if(sessions[0].load())stop("root_discontinuity");previousGen=0;}
        if(previousGen)freeze(c.rbx,gen,slot); // Joining an incomplete group always leaves the stock rendering intact.
        previousGen=gen;previousSlot=slot;previousManager=c.rbx;generationSeen=gen;
    }catch(const std::exception& e){stop(e.what());}
}
thread_local Addr producerFrame{};
// Decide only about known resources. Q-063 still blocks a completeness claim.
void decideKnown(GroupChoices& g){
    if(g.decided)return;g.decided=true;
    bool ready=!g.missing;
    for(const auto& ch:g.entries)if(ch.content)ready=ready && ch.session->pool.uploaded(ch.upload);
    if(!ready){for(auto& ch:g.entries)ch.content=0;trace("known_group_stock gen=%llu",g.generation);}
}
void selectRecord(SafetyHookContext& c){
    d1_lineage::clear_producer();producerFrame=0;if(halted || d1_lineage::faulted || !c.rdi || !c.rbx)return;
    auto mgr=field<Addr>(game,0x51c4480);if(!mgr)return;
    const auto gen=field<Id>(mgr,0x1f208);auto slot=field<unsigned>(mgr,0x1f200);
    const auto mode=field<unsigned>(c.rbx,0x4c);if(mode!=1 && mode!=2)return;
    const auto model=field<Addr>(c.rdi,0x2a0),record=c.r15;
    Choice chosen{};bool seen=false;
    {std::lock_guard held(groupLock);auto& g=groups[gen%groups.size()];
     if(g.generation!=gen || g.manager!=mgr || g.slot!=slot)return;
     for(auto& ch:g.entries)if(ch.model==model && ch.record==record){
        decideKnown(g);
        if(!seen || ch.unit==c.rdi){chosen=ch;seen=true;if(ch.unit==c.rdi)break;}
     }}
    if(!seen)return;auto n=natural(model);
    if(n.load!=chosen.load || !n.ib || field<Addr>(c.rbp,0x50)!=n.records || field<Addr>(c.rbx,0x10)!=n.vb ||
       field<Addr>(model,0x110)!=n.vb || field<Addr>(model,0x108)!=n.ib || field<Addr>(c.rbx,0x30)!=record ||
       field<unsigned>(c.rbx,0x70)!=chosen.physical){stop("producer_identity_changed");return;}
    d1_lineage::set_producer(++selection,gen,slot,c.rsi,c.rdi,record,n.vb,chosen.unit==c.rdi?chosen.content:0);
    producerFrame=c.rbp;
}
void leave(SafetyHookContext& c){if(producerFrame==c.rbp){producerFrame=0;d1_lineage::clear_producer();}}
struct Call {d1_lineage::Ticket t;List* list;Addr stack;};
thread_local Call nextDraw{};
void drawSite(SafetyHookContext& c){
    auto t=d1_lineage::take_draw(c);if(!t.birth)return;
    if(nextDraw.t.birth)stop("unconsumed_draw_ticket");
    nextDraw={t,reinterpret_cast<List*>(c.rcx),c.rsp};
}
Session* resolve(const d1_lineage::Ticket& t){
    std::lock_guard held(groupLock);auto& g=groups[t.generation%groups.size()];
    if(g.generation==t.generation && g.slot==t.slot)
        for(auto& c:g.entries)if(c.unit==t.unit && c.record==t.record && c.outer==t.outer && c.content==t.version)return c.session;
    return nullptr;
}
live_work::Member member(const d1_lineage::Ticket& t){return {t.birth,t.version,t.generation,t.unit,t.record,t.publication,t.prepare,t.slot,t.worker};}
namespace d1_lineage{
static void on_publish(Addr m,Id p,const Ticket& t){
    if(!t.version || halted)return;
    try {auto s=resolve(t);b0::require(s,"expired_publication");s->jobs.publish(m,p,member(t));}catch(const std::exception& e){stop(e.what());}
}
static void on_ready(Addr m,Id p,Id prep,unsigned workers,const std::vector<Ticket>& all){
    if(halted)return;
    try{
        std::map<Session*,std::vector<live_work::Member>> partitions;
        for(auto& t:all)if(t.version){auto s=resolve(t);b0::require(s,"expired_prepare");partitions[s].push_back(member(t));}
        for(auto& [s,b]:partitions)s->jobs.ready(m,p,prep,workers,b);
    }catch(const std::exception& e){stop(e.what());}
}
static void on_return(Id prep,Id pub,unsigned worker){try{for(auto& c:sessions)if(auto s=c.load())s->jobs.returned(prep,pub,worker);}catch(const std::exception& e){stop(e.what());}}
static void on_end(Id prep,Id pub){try{for(auto& c:sessions)if(auto s=c.load())s->jobs.ended(prep,pub);}catch(const std::exception& e){stop(e.what());}}
}
#include "record.inc"
#include "startup.inc"
#include "validation.inc"
#include "install.inc"
} // namespace route
