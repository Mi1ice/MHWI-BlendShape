// Include after Addr, read_at<T>, game, log and the SafetyHook declarations.
// Read-only observations at EXP-070/071/074/075 sites. One process, one capture window.
#pragma once
namespace d1_lineage {
struct Range {
    unsigned count{}, first{}, base{}, stride{}, offset{};
};
struct Ticket {
    uint64_t selection{}, generation{};
    unsigned slot{};
    Addr unit{}, record{};
    uint64_t version{};
    uint64_t birth{}, publication{}, prepare{};
    unsigned worker{};
    Addr entry{}, packet{}, state{}, outer{}, context{}, rootEntry{}, job{};
    uint64_t entryWord{};
    Range range{};
};
static void on_publish(Addr,uint64_t,const Ticket&);
static void on_ready(Addr,uint64_t,uint64_t,unsigned,const std::vector<Ticket>&);
static void on_return(uint64_t,uint64_t,unsigned);
static void on_end(uint64_t,uint64_t);
struct Producer {
    uint64_t selection{}, generation{};
    unsigned slot{};
    Addr context{}, unit{}, record{}, outer{};
    uint64_t version{};
    Range range{};
};
struct Allocation { Producer p{}; uint64_t birth{}; Addr stack{}, packet{}; };
struct Place { Addr context{}, table{}, entry{}; };
struct Node {
    // A qualified type-1 allocation or one specific observed type-18 construction.
    Ticket ticket{};
    uint64_t word{};
    std::vector<Place> places;
    Addr children{};
    unsigned childCount{};
    std::vector<size_t> childIds;
    std::vector<Addr> registrations;
};
struct Fold {
    Addr ctx{},stack{},dest{},packet{};
    unsigned mark{},count{};
    uint64_t birth{},gen{};
    std::vector<size_t> children;
    std::vector<uint64_t> childBirths;
};
struct Move {
    size_t node{};
    Addr ctx{},stack{},sourceReg{},destination{};
    unsigned regIndex{};
    bool valid{};uint64_t birth{};
};
struct Hit { size_t node{}; Addr entry{}; uint64_t word{}; };
struct Publication {
    uint64_t id{}, gen{};
    unsigned slot{}, count{};
    Addr manager{}, table{};
    std::vector<Hit> hits;
};
struct Pending {
    uint64_t id{},pub{},gen{};
    Addr manager{},caller{},stack{};
    unsigned workers{};
    bool ready{};
    std::vector<Ticket> work;
};
struct Batch { Pending prep; bool active{}; unsigned waits{}; };
static std::atomic<bool> armed{}, collecting{};
static std::atomic<bool> faulted{};
static std::atomic<uint64_t> births{},publications{},preparations{};
static std::mutex mutex;
static std::vector<Node> nodes;
static std::array<Publication,2> roots;
static std::vector<Batch> batches;
static thread_local Producer producer;
static thread_local Allocation allocated;
static thread_local Fold folding;
static thread_local Move relocating;
static thread_local Publication beforeStore;
static thread_local Pending prep;
static thread_local uint64_t executing;
static thread_local Ticket dispatched;
static uint64_t firstGroup{};

static constexpr bool checkApi=true;
static std::vector<uint64_t> apiConsumed;
static constexpr unsigned bound=131072;
static std::array<SafetyHookMid,22> hooks;

static bool capturing() {return collecting.load(std::memory_order_acquire);}
// Keep evidence; a fault poisons the entire window, even
// if draws already have provisional predictions in the caller's journal.
static void fault(const char* why,Addr at=0) {
    faulted.store(true,std::memory_order_release);
    if(armed.exchange(false)){stop(why);trace("d1_lineage_fault reason=%s at=%llx tid=%lu",why,at,GetCurrentThreadId());}
    collecting.store(false,std::memory_order_release);
}
static int read_exception(DWORD code) {
    return code==EXCEPTION_ACCESS_VIOLATION || code==EXCEPTION_IN_PAGE_ERROR ?
        EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH;
}
template<class T> static T read_at(Addr p,size_t offset) {
    __try {return field<T>(p,offset);}
    __except(read_exception(GetExceptionCode())) {fault("unreadable_observed_range",p);return {};}
}
static bool same_range(Addr first,Addr second,size_t bytes) {
    __try {return std::memcmp(reinterpret_cast<const void*>(first),reinterpret_cast<const void*>(second),bytes)==0;}
    __except(read_exception(GetExceptionCode())) {fault("unreadable_subtable_copy",first);return false;}
}
static Addr manager() {return read_at<Addr>(game,0x51c4480);}
static uint64_t generation(Addr m) {return m?read_at<uint64_t>(m,0x1f208):0;}
static void begin() {armed.store(true,std::memory_order_release);}
// The second window has new serials. Reset only the completed observation,
// after both CPU batches handed off and all evidence was copied to the journal.
static void api_complete(uint64_t birth) {
    std::lock_guard held(mutex);
    if(std::find(apiConsumed.begin(),apiConsumed.end(),birth)!=apiConsumed.end()) fault("duplicate_actual_draw",birth);
    else apiConsumed.push_back(birth);
}
static void set_producer(uint64_t selection,uint64_t gen,unsigned slot,Addr ctx,
                         Addr unit,Addr record,Addr outer,uint64_t version) {
    producer={}; allocated={};
    if(!armed.load(std::memory_order_acquire) || !selection) return;
    std::lock_guard held(mutex);
    if(!armed.load()) return;
    if(!gen || slot>1 || !ctx || !unit || !record || !outer) {
        fault("invalid_producer",ctx); return;
    }
    if(!firstGroup) firstGroup=gen;
    if(gen<firstGroup) return;
    // 222EE31, 222EE36 and 222EEFF..222EF2A source these values from the
    // actual MOD3 physical record. They are consistency checks, shared by peers.
    const Range range={read_at<unsigned>(record,0x20),read_at<unsigned>(record,0x1c),
                       read_at<unsigned>(record,0x24),read_at<unsigned char>(record,0xe),read_at<unsigned>(record,0x14)};
    producer={selection,gen,slot,ctx,unit,record,outer,version,range};
    collecting.store(true,std::memory_order_release);
}
static void clear_producer() {producer={}; allocated={};}
static bool in_range(Addr address,Addr start,unsigned count) {
    return start && count<=bound && address>=start && !( (address-start)%16 ) && (address-start)/16<count;
}
static bool exact(Addr entry,const Node& node) {
    return read_at<Addr>(entry,8)==node.ticket.packet && read_at<uint64_t>(entry,0)==node.word;
}
static bool same_geometry(Addr pkt,Addr state,Addr outer,const Range& range) {
    return state && read_at<Addr>(state,0)==outer && read_at<unsigned char>(state,0x20)==range.stride &&
           read_at<unsigned>(state,0x24)==range.offset && read_at<unsigned>(pkt,0x40)==range.count &&
           read_at<unsigned>(pkt,0x44)==range.first && read_at<unsigned>(pkt,0x48)==range.base;
}
static bool still_in_use(const Node& n) {
    // End of this observed CPU borrow only. A replay through a new or unknown
    // source must establish a fresh chain and cannot use the old ticket.
    for(const auto& b:batches) if(!b.active && b.prep.gen==n.ticket.generation+1 &&
        b.waits==(1u<<b.prep.workers)-1) return false;
    return true;
}
static void allocation(SafetyHookContext& c) {
    allocated={};
    if(!capturing() || !c.rax) return;
    // Every type-1 allocation at this site is observed, including unselected units.
    // Recycling a watched address during the short window invalidates any retained reference.
    std::lock_guard held(mutex);
    for(const auto& n:nodes) if(n.ticket.packet==c.rax && still_in_use(n)) {fault("watched_address_reallocated",c.rax);return;}
    if(producer.selection && producer.context==c.rdi)
        allocated={producer,++births,c.rsp,c.rax};
}
static bool store_node(Node n){
    for(auto& previous:nodes)if(!previous.ticket.birth){previous=std::move(n);return true;}
    if(nodes.size()==2048){fault("node_capacity",n.ticket.packet);return false;}
    nodes.push_back(std::move(n));return true;
}
static void append(SafetyHookContext& c) {
    const auto a=allocated;
    allocated={};
    if(!capturing() || !producer.selection || producer.context!=c.rdi) return;
    const Addr pkt=c.rbx,entry=c.r8,state=read_at<Addr>(pkt,0x18);
    // A selection can also build other records. Do not borrow its identity for them.
    if((read_at<unsigned>(pkt,0)&31)!=1 || !same_geometry(pkt,state,producer.outer,producer.range)) return;
    std::lock_guard held(mutex);
    const auto table=read_at<Addr>(c.rdi,0x2b78);
    const auto count=read_at<unsigned>(c.rdi,0x2b80);
    if(!a.birth || a.p.selection!=producer.selection || a.packet!=pkt || a.stack!=c.rsp ||
       !count || count>bound || !table || entry!=table+16ull*(count-1) || read_at<Addr>(entry,8)!=pkt) {
        fault("unpaired_packet_birth",pkt);return;
    }

    Node n;
    auto& t=n.ticket;
    t.selection=a.p.selection;t.generation=a.p.generation;t.slot=a.p.slot;t.unit=a.p.unit;t.record=a.p.record;
    t.version=a.p.version;t.birth=a.birth;t.packet=pkt;t.state=state;t.outer=a.p.outer;t.context=a.p.context;t.range=a.p.range;
    // The birth observer precedes 23C9E4D..57. Verifiable final lower word, with
    // preserved upper four bytes. The next observed actual copy must agree.
    n.word=(read_at<uint64_t>(entry,0)&0xffffffff00000000ull) |
           ((static_cast<unsigned>(c.rdx)&0xf8000000u)|(static_cast<unsigned>(c.rcx)&0x07ffffffu));
    n.places.push_back({c.rdi,table,entry});
    store_node(n);
    trace("d1_birth birth=%llu selection=%llu gen=%llu slot=%u unit=%llx record=%llx version=%llu ctx=%llx packet=%llx state=%llx outer=%llx source=%llx table=%llx word=%llx stack=%llx tid=%lu",
        t.birth,t.selection,t.generation,t.slot,t.unit,t.record,t.version,t.context,pkt,state,t.outer,entry,table,n.word,c.rsp,GetCurrentThreadId());
}
static void flat(SafetyHookContext& c) {
    if(!capturing()) return;
    std::lock_guard held(mutex);
    const auto gen=generation(manager());
    const Addr ctx=c.r15-0x2b78, source=read_at<Addr>(c.r15,0), table=read_at<Addr>(c.rbx,0x2b78);
    const unsigned count=static_cast<unsigned>(c.rdi),offset=read_at<unsigned>(c.rbx,0x2b80);
    if(!count) return;
    if(count>bound || offset>bound-count || !table || !source) {fault("invalid_flat_range",ctx);return;}
    const Addr dest=table+16ull*offset;
    for(auto& n:nodes) {
        if(n.ticket.generation!=gen) continue;
        const auto previous=n.places.size();
        for(size_t i=0;i<previous;++i) {
            const auto loc=n.places[i];
            if(loc.context!=ctx || loc.table!=source || !in_range(loc.entry,source,count) || !exact(loc.entry,n)) continue;
            const Addr copied=dest+(loc.entry-source);
            if(!exact(copied,n)) {fault("flat_copy_mismatch",copied);return;}
            if(n.places.size()>=32) {fault("copy_capacity",copied);return;}
            n.places.push_back({c.rbx,table,copied});
            trace("d1_flat birth=%llu gen=%llu src_ctx=%llx ctx=%llx src=%llx dst=%llx word=%llx",
                n.ticket.birth,gen,ctx,c.rbx,loc.entry,copied,n.word);
        }
    }
}
static void copy_fold(SafetyHookContext& c,Addr dest) {
    folding={};
    if(!capturing()) return;
    std::lock_guard held(mutex);
    const auto gen=generation(manager());
    const unsigned mark=static_cast<unsigned>(c.rax),count=static_cast<unsigned>(c.rbp);
    const unsigned all=read_at<unsigned>(c.rbx,0x2b80);
    if(mark>all || count!=all-mark || count>bound) {fault("invalid_fold_range",c.rbx);return;}
    if(!count) return;
    const auto tab=read_at<Addr>(c.rbx,0x2b78), source=tab+16ull*mark;
    if(!dest || !tab) {fault("missing_fold_table",c.rbx);return;}
    for(size_t i=0;i<nodes.size();++i) {
        const auto& n=nodes[i];
        if(n.ticket.generation!=gen) continue;
        unsigned matches=0;
        Addr old{};
        for(const auto& loc:n.places) {
            if(loc.context!=c.rbx || loc.table!=tab || !in_range(loc.entry,source,count) || !exact(loc.entry,n)) continue;
            if(old==loc.entry) continue;
            old=loc.entry;++matches;
            if(!exact(dest+(old-source),n)) {fault("fold_copy_mismatch",old);return;}
        }
        if(matches>1) {fault("ambiguous_fold_input",n.ticket.packet);return;}
        if(!matches) continue;
        folding.children.push_back(i);folding.childBirths.push_back(n.ticket.birth);
        trace("d1_fold_copy child_birth=%llu gen=%llu ctx=%llx old=%llx new=%llx table=%llx word=%llx",
            n.ticket.birth,gen,c.rbx,old,dest+(old-source),dest,n.word);
    }
    if(folding.children.empty()) return;
    folding.ctx=c.rbx;folding.stack=c.rsp;folding.dest=dest;folding.mark=mark;folding.count=count;folding.gen=gen;
}
static void fold_a(SafetyHookContext& c) {copy_fold(c,c.rdi);}
static void fold_b(SafetyHookContext& c) {copy_fold(c,c.rsi);}
static void alloc_fold(SafetyHookContext& c) {
    if(!capturing()) return;
    std::lock_guard held(mutex);
    for(const auto& n:nodes) if(c.rax && n.ticket.packet==c.rax && still_in_use(n)) {fault("watched_address_reallocated",c.rax);return;}
    if(folding.children.empty()) return;
    if(folding.stack!=c.rsp || folding.ctx!=c.rbx || !c.rax) {fault("fold_allocation",c.rax);return;}
    folding.birth=++births;folding.packet=c.rax;
}
static void commit_fold(SafetyHookContext& c) {
    if(!capturing() || folding.children.empty()) return;
    auto f=std::move(folding);folding={};
    std::lock_guard held(mutex);
    const auto table=read_at<Addr>(c.rbx,0x2b78);
    const unsigned ri=static_cast<unsigned>(c.rax);
    const Addr reg=c.rbx+0x1da48+8ull*ri;
    if(!f.birth || f.stack!=c.rsp || f.ctx!=c.rbx || c.r9!=f.packet || !table || ri>=256 ||
       read_at<unsigned>(c.rbx,0x1e248)!=ri+1 || read_at<Addr>(reg,0)!=c.r9 ||
       c.r8!=table+16ull*f.mark || read_at<unsigned>(c.rbx,0x2b80)!=f.mark+1 || read_at<Addr>(c.r8,8)!=c.r9 ||
       (read_at<unsigned>(c.r9,0)&31)!=18 || read_at<Addr>(c.r9,0x18)!=f.dest || read_at<unsigned>(c.r9,0x20)!=f.count) {
        fault("fold_registration",c.r9);return;
    }

    Node n;n.ticket.packet=c.r9;n.ticket.birth=f.birth;n.ticket.generation=f.gen;
    n.word=read_at<uint64_t>(c.r8,0);n.places.push_back({c.rbx,table,c.r8});n.children=f.dest;n.childCount=f.count;
    for(size_t i=0;i<f.children.size();++i)
        if(nodes[f.children[i]].ticket.birth!=f.childBirths[i] || nodes[f.children[i]].ticket.generation!=f.gen){
            fault("retired_fold_source",f.packet);return;}
    n.childIds=std::move(f.children);n.registrations.push_back(reg);
    for(const auto id:n.childIds) trace("d1_fold parent_birth=%llu child_birth=%llu gen=%llu ctx=%llx packet=%llx source=%llx child_table=%llx count=%u reg=%llx",
        f.birth,nodes[id].ticket.birth,f.gen,c.rbx,c.r9,c.r8,n.children,n.childCount,reg);
    store_node(std::move(n));
}
static void move_before(SafetyHookContext& c) {
    relocating={};
    if(!capturing()) return;
    std::lock_guard held(mutex);
    const unsigned regIndex=read_at<unsigned>(c.rbx,0x1e248);
    for(size_t i=0;i<nodes.size();++i) {
        const auto& n=nodes[i];
        if(!n.children || n.ticket.packet!=c.rsi || n.ticket.generation!=generation(manager())) continue;
        const auto old=read_at<Addr>(c.rsi,0x18), sourceCtx=c.r15-0x2b78;
        const Addr start=sourceCtx+0x1da48;
        const unsigned total=read_at<unsigned>(sourceCtx,0x1e248);
        if(!c.rdi || !old || n.children!=old || n.childCount!=read_at<unsigned>(c.rsi,0x20) ||
           regIndex>=256 || total>256 || c.r14<start || c.r14>=start+total*8ull || (c.r14-start)%8 ||
           read_at<Addr>(c.r14,0)!=c.rsi ||
           std::find(n.registrations.begin(),n.registrations.end(),c.r14)==n.registrations.end() ||
           !same_range(old,c.rdi,16ull*n.childCount)) {
            fault("unproven_subtable_move",c.rsi);return;
        }
        relocating={i,c.rbx,c.rsp,c.r14,c.rdi,regIndex,true,n.ticket.birth};
    }
}
static void move_after(SafetyHookContext& c) {
    auto m=relocating;relocating={};
    if(!capturing() || !m.valid) return;
    std::lock_guard held(mutex);
    auto& n=nodes[m.node];
    const Addr reg=c.rbx+0x1da48+8ull*m.regIndex;
    if(n.ticket.birth!=m.birth || c.rsp!=m.stack || c.rbx!=m.ctx || c.r14!=m.sourceReg+8 || c.rsi!=n.ticket.packet ||
       read_at<Addr>(c.rsi,0x18)!=m.destination || read_at<unsigned>(c.rbx,0x1e248)!=m.regIndex+1 ||
       read_at<Addr>(reg,0)!=c.rsi) {fault("unpaired_subtable_move",c.rsi);return;}
    trace("d1_move birth=%llu gen=%llu old=%llx new=%llx src_reg=%llx dst_reg=%llx",
        n.ticket.birth,n.ticket.generation,n.children,m.destination,m.sourceReg,reg);
    n.children=m.destination;n.registrations.push_back(reg);
}
// Sorting permutes entries within a table. Require the same
// constructed table, the same complete entry and a unique root path to its birth.
static constexpr size_t none=static_cast<size_t>(-1);
static size_t find_node(const Publication& root,Addr table,Addr entry,size_t parent) {
    size_t result=none;
    for(size_t i=0;i<nodes.size();++i) {
        const auto& n=nodes[i];
        if(n.ticket.generation!=root.gen || !exact(entry,n)) continue;
        bool connected=false;
        if(parent==none) {
            for(const auto& p:n.places) if(p.context==root.manager+0x710 && p.table==table) connected=true;
        } else {
            const auto& owner=nodes[parent];
            connected=owner.children==table &&
                std::find(owner.childIds.begin(),owner.childIds.end(),i)!=owner.childIds.end();
        }
        if(!connected) continue;
        if(result!=none) {fault("ambiguous_tree_entry",entry);return none;}
        result=i;
    }
    return result;
}
static bool stock_candidate(Addr pkt) {
    const auto state=read_at<Addr>(pkt,0x18);
    if(!state) return false;
    const auto outer=read_at<Addr>(state,0);
    for(const auto& n:nodes) if(n.ticket.selection && n.ticket.outer==outer &&
                                same_geometry(pkt,state,outer,n.ticket.range)) return true;
    return false;
}
static bool scan_root(Publication& root,Addr table,unsigned count,size_t parent,bool known,
                      unsigned depth,unsigned& inspected) {
    if(depth>16 || (!table && count) || count>bound-inspected) {fault("incomplete_root",table);return false;}
    inspected+=count;
    for(unsigned i=0;i<count;++i) {
        const Addr entry=table+16ull*i,pkt=read_at<Addr>(entry,8);
        if(!pkt) continue;
        const auto kind=read_at<unsigned>(pkt,0)&31;
        if(kind!=18 && (kind!=1 || !stock_candidate(pkt))) continue;
        const size_t id=known?find_node(root,table,entry,parent):none;
        if(kind==18) {
            const auto child=read_at<Addr>(pkt,0x18);
            const auto length=read_at<unsigned>(pkt,0x20);
            if(id!=none && (nodes[id].children!=child || nodes[id].childCount!=length)) {
                fault("untraced_child_table",pkt);return false;
            }
            if(!scan_root(root,child,length,id,id!=none,depth+1,inspected)) return false;
            continue;
        }
        if(id==none || !nodes[id].ticket.selection || nodes[id].ticket.state!=read_at<Addr>(pkt,0x18)) {
            trace("d1_missing_stock pub=%llu gen=%llu slot=%u depth=%u table=%llx entry=%llx word=%llx packet=%llx state=%llx parent_proven=%u known_nodes=%zu",
                root.id,root.gen,root.slot,depth,table,entry,read_at<uint64_t>(entry,0),pkt,read_at<Addr>(pkt,0x18),unsigned(known),nodes.size());
            fault("unproven_stock_leaf",pkt);return false;
        }
        for(const auto& h:root.hits) if(h.node==id) {fault("duplicate_root_leaf",pkt);return false;}
        root.hits.push_back({id,entry,read_at<uint64_t>(entry,0)});
    }
    return true;
}
static bool same_publication(Addr m,unsigned slot,const Publication& p) {
    return p.id && p.manager==m && p.slot==slot && p.table==read_at<Addr>(m,0x1f3b0+8*slot) &&
           p.count==read_at<unsigned>(m,0x1f3c0+4*slot);
}
static void pre_store(SafetyHookContext& c) {
    beforeStore={};
    if(!capturing() || c.rbx!=manager()) return;
    std::lock_guard held(mutex);
    const auto g=generation(c.rbx);
    const unsigned slot=read_at<unsigned>(c.rbx,0x1f200);
    if(slot>1 || g<firstGroup) return;
    beforeStore.manager=c.rbx;beforeStore.slot=slot;beforeStore.gen=g;
    beforeStore.table=read_at<Addr>(c.rbx,0x3288);beforeStore.count=static_cast<unsigned>(c.rax);
}
static void publish(SafetyHookContext& c) {
    if(!capturing() || c.rbx!=manager()) return;
    std::lock_guard held(mutex);
    const auto g=generation(c.rbx);
    const auto slot=read_at<unsigned>(c.rbx,0x1f200);
    if(slot>1) {fault("unsupported_slot",c.rbx);return;}
    // Every publication replaces that physical slot, even outside the chosen groups.
    if(g<firstGroup) {roots[slot]={};return;}
    auto p=std::move(beforeStore);beforeStore={};p.id=++publications;
    if(p.gen!=g || !same_publication(c.rbx,slot,p) || read_at<unsigned char>(c.rbx,0x93)!=1) {
        fault("publication_stores",c.rbx);return;
    }
    unsigned inspected=0;
    if(!scan_root(p,p.table,p.count,none,true,0,inspected)) return;
    for(const auto& n:nodes) {
        if(!n.ticket.selection || n.ticket.generation!=g) continue;
        const auto id=static_cast<size_t>(&n-nodes.data());
        const bool found=std::any_of(p.hits.begin(),p.hits.end(),[&](const Hit& h){return h.node==id;});
        if(!found) {fault("born_leaf_missing_in_publication",n.ticket.packet);return;}
    }
    for(const auto& h:p.hits) trace("d1_publish pub=%llu gen=%llu slot=%u root=%llx birth=%llu entry=%llx word=%llx",
        p.id,p.gen,slot,p.table,nodes[h.node].ticket.birth,h.entry,h.word);
    if(const auto& old=roots[slot];old.id) {
        const bool handed=std::any_of(batches.begin(),batches.end(),[&](const auto& b){
            return b.prep.pub==old.id && !b.active && b.waits==(1u<<b.prep.workers)-1;
        });
        if(g!=old.gen+2 || !handed){fault("duplicate_or_unfinished_publication",c.rbx);return;}
        trace("slot_handoff slot=%u old_pub=%llu old_gen=%llu new_gen=%llu",slot,old.id,old.gen,g);
    }
    for(auto h:p.hits)on_publish(p.manager,p.id,nodes[h.node].ticket);
    // Drop only our source records for the replaced publication. An unexpected
    // future borrow cannot inherit the replacement's credentials.
    if(auto retired=roots[slot].gen;retired){
        for(auto& n:nodes)if(n.ticket.generation==retired)n={};
        std::erase_if(batches,[&](const Batch& batch){return !batch.active && batch.prep.pub==roots[slot].id;});
    }
    roots[slot]=std::move(p);
}
static void prepare(SafetyHookContext& c) {
    prep={};
    if(!capturing() || c.rcx!=manager()) return;
    std::lock_guard held(mutex);
    const auto g=generation(c.rcx);
    if(g<=firstGroup) return;
    const auto current=read_at<unsigned>(c.rcx,0x1f200);
    if(current>1 || read_at<unsigned char>(c.rcx,0x93)!=1) {fault("unsupported_prepare_mode",c.rcx);return;}
    const auto slot=current^1u;
    const auto& root=roots[slot];
    if(!same_publication(c.rcx,slot,root) || root.gen+1!=g) {fault("missing_root_publication",c.rcx);return;}
    Publication read=root;
    read.hits.clear();unsigned inspected=0;
    if(!scan_root(read,read.table,read.count,none,true,0,inspected)) return;
    if(read.hits.size()!=root.hits.size()) {fault("root_changed_before_prepare",root.table);return;}
    for(size_t i=0;i<read.hits.size();++i) {
        const auto &a=read.hits[i],&b=root.hits[i];
        if(a.node!=b.node || a.entry!=b.entry || a.word!=b.word) {fault("prepare_path_changed",a.entry);return;}
    }
    prep.id=++preparations;prep.pub=root.id;prep.gen=g;prep.manager=c.rcx;
    prep.stack=c.rsp+8;prep.caller=read_at<Addr>(c.rsp,0)-game;
    trace("d1_prepare prep=%llu pub=%llu gen=%llu selected=%u root=%llx hits=%zu tid=%lu",
        prep.id,prep.pub,g,slot,root.table,read.hits.size(),GetCurrentThreadId());
}
static void ready(SafetyHookContext& c) {
    if(!capturing() || !prep.id) return;
    std::unique_lock held(mutex);
    const auto g=generation(c.r13);
    if(prep.manager!=c.r13 || prep.gen!=g) {fault("mismatched_prepare",c.r13);return;}
    const auto current=read_at<unsigned>(c.r13,0x1f200);
    if(current>1) {fault("worker_slot",c.r13);return;}
    const auto& root=roots[current^1u];
    const unsigned workers=read_at<unsigned>(c.r13,0x68d14),count=read_at<unsigned>(c.r13,0x7af28);
    const Addr table=read_at<Addr>(c.r13,0x7af18);
    if(prep.pub!=root.id || !same_publication(c.r13,current^1u,root) || !workers || workers>8 || !table || count>bound) {
        fault("invalid_prepared_range",c.r13);return;
    }
    for(unsigned w=0;w<workers;++w) {
        const Addr job=c.r13+0x68d18+0x2420ull*w,start=read_at<Addr>(job,8),end=read_at<Addr>(job,16);
        if(start<table || end<start || end>table+16ull*count || ((start-table)|(end-start))%16) {
            fault("worker_outside_prepared_range",job);return;
        }
        for(Addr entry=start;entry<end;entry+=16) {
            const auto pkt=read_at<Addr>(entry,8);
            if(!pkt || (read_at<unsigned>(pkt,0)&31)!=1 || !stock_candidate(pkt)) continue;
            size_t matches=0;
            Ticket t{};
            for(const auto& h:root.hits) {
                const auto& n=nodes[h.node];
                if(!exact(entry,n) || n.ticket.packet!=pkt || n.ticket.state!=read_at<Addr>(pkt,0x18)) continue;
                t=n.ticket;t.rootEntry=h.entry;++matches;
            }
            if(matches!=1) {fault("ambiguous_or_missing_prepared_source",entry);return;}
            for(const auto& used:prep.work) if(used.birth==t.birth) {fault("duplicate_worker_copy",entry);return;}
            t.publication=root.id;t.prepare=prep.id;t.worker=w;t.entry=entry;t.job=job;t.entryWord=read_at<uint64_t>(entry,0);
            prep.work.push_back(t);
            trace("d1_work prep=%llu pub=%llu birth=%llu gen=%llu root_entry=%llx srcword=%llx worker=%u job=%llx start=%llx end=%llx entry=%llx packet=%llx",
                prep.id,root.id,t.birth,t.generation,t.rootEntry,read_at<uint64_t>(entry,0),w,job,start,end,entry,pkt);
        }
    }
    if(prep.work.size()!=root.hits.size()) {fault("missing_worker_copy",table);return;}
    held.unlock(); // prep belongs to this thread until dispatch.
    on_ready(prep.manager,prep.pub,prep.id,workers,prep.work);
    prep.workers=workers;prep.ready=true;
}
static void start_execution(Addr mgr,Addr stack,Addr caller) {
    executing=0;
    if(!capturing() || !prep.id) return;
    std::lock_guard held(mutex);
    if(!prep.ready || prep.manager!=mgr || prep.stack!=stack || prep.caller!=caller || prep.gen!=generation(mgr)) {
        fault("unpaired_prepare_execution",mgr);return;
    }
    if(batches.size()>=8) {fault("duplicate_execution",mgr);return;}
    for(const auto& b:batches) if(b.active || b.prep.pub==prep.pub) {fault("ambiguous_execution",mgr);return;}
    executing=prep.id;
    trace("d1_execute prep=%llu pub=%llu workers=%u tid=%lu",executing,prep.pub,prep.workers,GetCurrentThreadId());
    batches.push_back({std::move(prep),true,0});prep={};
}
static void exec_a(SafetyHookContext& c) {start_execution(c.rbx,c.rsp,0x229ac29);}
static void exec_b(SafetyHookContext& c) {start_execution(c.rdi,c.rsp,0x229cc3d);}
static void alternate(SafetyHookContext& c) {
    if(!capturing() || !executing) return;
    std::lock_guard held(mutex);fault("non_parallel_execution",c.rdi);
}
static void waited(SafetyHookContext& c) {
    if(!capturing() || !executing) return;
    std::lock_guard held(mutex);
    for(auto& b:batches) if(b.active && b.prep.id==executing) {
        const auto w=static_cast<unsigned>(c.rbx);
        if(c.rdi!=b.prep.manager || w>=b.prep.workers || static_cast<unsigned>(c.rax)!=WAIT_OBJECT_0 ||
           (b.waits&(1u<<w))) {fault("invalid_worker_wait",c.rdi);return;}
        on_return(b.prep.id,b.prep.pub,w);b.waits|=1u<<w;
    }
}
static void end(SafetyHookContext& c) {
    if(!capturing() || !executing) return;
    std::lock_guard held(mutex);
    for(auto& b:batches) if(b.active && b.prep.id==executing) {
        b.active=false;
        if(c.rdi!=b.prep.manager || b.waits!=(1u<<b.prep.workers)-1) {fault("incomplete_worker_return",c.rdi);return;}
        if(checkApi)for(const auto& t:b.prep.work)
            if(std::find(apiConsumed.begin(),apiConsumed.end(),t.birth)==apiConsumed.end()){
                fault("worker_ticket_without_actual_draw",t.birth);return;
            }
        on_end(b.prep.id,b.prep.pub);
        trace("d1_execution_end prep=%llu pub=%llu waits=%u gen=%llu",executing,b.prep.pub,b.waits,b.prep.gen);
        for(const auto& t:b.prep.work) std::erase(apiConsumed,t.birth);
    }
    executing=0;
}
static void dispatch(SafetyHookContext& c) {
    dispatched={};
    if(!capturing() || !c.r8 || !c.rbx) return;
    const Addr job=read_at<Addr>(c.rbp,0x1778);
    std::lock_guard held(mutex);
    // Ignore unrelated type-1 packets. For a watched packet, only its active Worker
    // interval and actual iterator entry can carry the ticket across this call.
    for(const auto& b:batches) if(b.active) for(const auto& t:b.prep.work) {
        if(t.packet!=c.rbx || t.entry!=c.r8) continue;
        if(dispatched.birth || !job || job!=t.job || (b.waits&(1u<<t.worker)) || read_at<Addr>(job,8)!=c.r8+16 ||
           read_at<Addr>(c.r8,8)!=c.rbx || read_at<Addr>(c.rbx,0x18)!=t.state ||
           read_at<Addr>(t.state,0)!=t.outer || read_at<uint64_t>(c.r8,0)!=t.entryWord) {
            fault("invalid_dispatch_borrow",c.r8);dispatched={};return;
        }
        dispatched=t;
    }
}
static Ticket take_draw(SafetyHookContext& c) {
    const auto t=dispatched;dispatched={};
    if(!t.birth || !capturing()) return {};
    std::lock_guard held(mutex);
    if(c.rdi!=t.packet || read_at<Addr>(t.entry,8)!=c.rdi || read_at<Addr>(c.rdi,0x18)!=t.state ||
       !c.rcx || !c.rsi || !read_at<Addr>(c.rsi,8) || read_at<Addr>(read_at<Addr>(c.rsi,8),0x20)!=c.rcx ||
       !same_geometry(c.rdi,t.state,t.outer,t.range)) {fault("dispatch_draw_mismatch",c.rdi);return {};}
    for(const auto& b:batches) if(b.active && b.prep.id==t.prepare && !(b.waits&(1u<<t.worker))) {
        trace("d1_record birth=%llu selection=%llu gen=%llu pub=%llu prep=%llu worker=%u job=%llx entry=%llx packet=%llx list=%llx tid=%lu",
            t.birth,t.selection,t.generation,t.publication,t.prepare,t.worker,t.job,t.entry,t.packet,c.rcx,GetCurrentThreadId());
        return t;
    }
    fault("expired_dispatch",t.entry);return {};
}
static bool install() {
    struct Site {Addr rva; const char* signature; void(*call)(SafetyHookContext&);};
    const Site sites[]={
        {0x23c9d7d,"\x48\x8b\xd8\x83\x20\xe1\x83\x08",allocation},
        {0x23c9e48,"\x48\x8b\x5c\x24\x30\x33\xca\x81",append},
        {0x23cad04,"\x01\xbb\x80\x2b\x00\x00\x41\x8b",flat},
        {0x23ca7ee,"\x89\x83\x80\x2b\x00\x00\xe8\xd7",fold_a},
        {0x23ca7f9,"\x4c\x8b\xc8\x83\x20\xf2\x83\x08",alloc_fold},
        {0x23ca87b,"\x48\x8b\x83\xe0\xea\x01\x00\x48",commit_fold},
        {0x23cab2f,"\x89\x83\x80\x2b\x00\x00\xe8\x96",fold_b},
        {0x23cab3a,"\x4c\x8b\xc8\x83\x20\xf2\x83\x08",alloc_fold},
        {0x23cabbc,"\x48\x8b\x83\xe0\xea\x01\x00\x48",commit_fold},
        {0x23cad93,"\x48\x89\x7e\x18\x49\x83\xc6\x08",move_before},
        {0x23cadaf,"\x48\x83\xed\x01\x0f\x85\x69\xff",move_after},
        {0x229a581,"\x8b\x8b\x00\xf2\x01\x00\x89\x84",pre_store},
        {0x229a5a3,"\x8b\x83\xa8\x32\x00\x00\x89\x83",publish},
        {0x229cee0,"\x48\x89\x4c\x24\x08\x55\x53\x56",prepare},
        {0x229eca0,"\x48\x81\xc4\xc8\x9a\x01\x00\x41",ready},
        {0x229ac29,"\x48\x8b\xcb\xe8\xef\x20\x00\x00",exec_a},
        {0x229cc3d,"\x48\x8b\xcf\xe8\xdb\x00\x00\x00",exec_b},
        {0x229ce53,"\xff\xc3\x3b\x9f\x14\x8d\x06\x00",waited},
        {0x229ce5f,"\x48\x8b\x47\x78\x48\x8b\x88\x28",alternate},
        {0x229ceb7,"\x33\xd2\x48\x8b\xcf\xe8\x7f\xb7",alternate},
        {0x229cec1,"\x48\x8b\x4f\x78\x48\x8b\x5c\x24",end},
        {0x2298705,"\x48\x8b\x07\x48\x8d\x54\x24\x20",dispatch},
    };
    static_assert(std::size(sites)==hooks.size());
    for(const auto& s:sites) if(std::memcmp(reinterpret_cast<void*>(game+s.rva),s.signature,8)) {
        trace("d1_lineage_unsupported site=%llx",s.rva);return false;
    }
    for(size_t i=0;i<std::size(sites);++i) {
        hooks[i]=safetyhook::create_mid(reinterpret_cast<void*>(game+sites[i].rva),sites[i].call);
        if(!hooks[i]) {trace("d1_lineage_install_failed site=%llx",sites[i].rva);return false;}
    }
    return true;
}
}
