// Diagnostic only. Run in this console process. The witness reservations are
// PAGE_NOACCESS, are never committed, and are not used for code or hooks.
#define NOMINMAX
#include <windows.h>
#include <safetyhook.hpp>
#include <cstdio>
#include <cstdlib>
#ifdef CANDIDATE_VM_RECEIPTS
#include "candidate/reservation_diagnostics.hpp"
extern "C" void mhwi_attempt_result(const char*,void*,const safetyhook::InlineHook::Error*) noexcept {
    std::abort(); // This fixture never installs a hook.
}
#endif

namespace {
[[noreturn]] void fail(const char* step) { std::fprintf(stderr, "FAIL %s\n",step); std::exit(1); }
void* reserve(uintptr_t at, size_t n, bool expect) {
    auto p = VirtualAlloc(reinterpret_cast<void*>(at),n,MEM_RESERVE,PAGE_NOACCESS);
    const auto error = p ? 0ul : GetLastError();
    std::printf("reserve requested=%p size=%zx result=%p",reinterpret_cast<void*>(at),n,p);
    if (!p) std::printf(" win32=%lu",error);
    std::puts("");
    if (!!p != expect || (at && p && reinterpret_cast<uintptr_t>(p)!=at)) fail("reservation");
    return p;
}
void release(void* p) { if(!VirtualFree(p,0,MEM_RELEASE)) fail("release"); }
MEMORY_BASIC_INFORMATION query(uintptr_t at) {
    MEMORY_BASIC_INFORMATION q{};
    if (!VirtualQuery(reinterpret_cast<void*>(at),&q,sizeof(q))) {
        auto err=GetLastError(); std::printf("query_error=%lu\n",err); fail("query");
    }
    std::printf("query at=%p base=%p allocation_base=%p size=%zx state=%lx\n",
        reinterpret_cast<void*>(at),q.BaseAddress,q.AllocationBase,q.RegionSize,q.State);
    return q;
}
void test(bool forward, size_t g, size_t page) {
    auto owner=safetyhook::Allocator::create();
    void* arena=reserve(0,24*g,true);
    auto b=reinterpret_cast<uintptr_t>(arena); release(arena);
    const size_t low_n=forward ? 16*g+page : g;
    const size_t top=forward ? 20*g : 6*g;
    auto low=reserve(b,low_n,true);
    auto barrier=reserve(b+top, (forward?2:8)*g,true);
    auto middle=forward?nullptr:reserve(b+4*g,page,true);
    uintptr_t target=b+(forward ? 15*g+32 : 6*g+32);
    size_t size=forward?g:2*g, distance=forward?4*g:6*g;
    auto inside=b+(forward ? low_n : 5*g);
    auto witness=b+(forward ? 17*g : 2*g);
    std::printf("case=%s B=%p target=%p size=%zx distance=%zx\n",
        forward?"forward":"backward",arena,reinterpret_cast<void*>(target),size,distance);
    if(query(target).State!=MEM_RESERVE || query(b+top).State!=MEM_RESERVE) fail("guards");
    if(middle && query(b+4*g).State!=MEM_RESERVE) fail("middle guard");
    auto free_region=query(inside), legal=query(witness);
    if(free_region.State!=MEM_FREE || legal.State!=MEM_FREE || legal.RegionSize<size ||
       witness%g || (witness>target?witness-target:target-witness)>distance) fail("layout");
    auto old=owner->allocate_near({reinterpret_cast<uint8_t*>(target)},size,distance);
    if(old){std::printf("old_library result=success address=%p\n",old->data()); fail("old control succeeded");}
    std::printf("old_library result=error allocator=%u\n",unsigned(old.error()));
    if(old.error()!=safetyhook::Allocator::Error::NO_MEMORY_IN_RANGE) fail("unexpected old result");
    // Independent OS calls. Their errors are not attributed to the library.
    reserve(inside,size,false);
    auto proof=reserve(witness,size,true);
    if(query(witness).State!=MEM_RESERVE) fail("witness state");
    release(proof);
    // The OS selects the address for this independent data-only control. The
    // window contains both occupied pages and a usable reservation interval.
    const auto lo=b+(forward?12:1)*g, end=b+(forward?19:12)*g;
    MEM_ADDRESS_REQUIREMENTS bounds{reinterpret_cast<void*>(lo),reinterpret_cast<void*>(end-1),g};
    MEM_EXTENDED_PARAMETER param{};
    param.Type=MemExtendedParameterAddressRequirements; param.Pointer=&bounds;
    auto selected=VirtualAlloc2(GetCurrentProcess(),nullptr,size,MEM_RESERVE,PAGE_NOACCESS,&param,1);
    if(!selected){const auto error=GetLastError();std::printf("os_data_query win32=%lu\n",error);fail("OS-selected data reservation");}
    auto addr=reinterpret_cast<uintptr_t>(selected);
    std::printf("os_selected_data at=%p low=%p end_exclusive=%p size=%zx\n",selected,bounds.LowestStartingAddress,
        reinterpret_cast<void*>(end),size);
    if(addr%g || addr<lo || addr>end-size || (addr>target?addr-target:target-addr)>distance ||
        query(addr).State!=MEM_RESERVE)fail("OS reservation outside test window");
    release(selected);
    if(middle)release(middle);
    release(barrier);release(low);
}
}
int main(){
    static_assert(sizeof(void*)==8);
#ifdef CANDIDATE_VM_RECEIPTS
    unsigned static receipts{};
    mhwi_vm::report=[](const mhwi_vm::Report& r,const char* why) noexcept {
        std::printf("library_summary target=%llx size=%zx distance=%zx queries=%u checked_legal=%u requests=%u query_failures=%u allocation_failures=%u termination=%s truncated=%u\n",
            r.target,r.size,r.distance,r.queries,r.legal_attempts,r.attempts,r.query_failures,r.allocation_failures,why,unsigned(r.queries>8||r.attempts>8));
        if(r.queries>8 || r.attempts>8 || !r.queries || !r.attempts || r.query_failures || r.result ||
            r.allocation_failures!=r.attempts || r.last_allocation_error!=ERROR_INVALID_ADDRESS || r.legal_attempts)fail("library receipts");
        for(unsigned i=0;i<r.queries;++i){const auto& q=r.regions[i]; std::printf("library_query at=%llx BaseAddress=%llx AllocationBase=%llx RegionSize=%zx State=%x\n",q.at,q.base,q.allocation,q.size,q.state);}
        for(unsigned i=0;i<r.attempts;++i){const auto& a=r.requests[i]; std::printf("library_allocation at=%llx size=%zx win32=%u\n",a.at,a.size,a.error);}
        ++receipts;
    };
#endif
    SYSTEM_INFO si{}; GetSystemInfo(&si);
    std::printf("page=%lu granularity=%lu\n",si.dwPageSize,si.dwAllocationGranularity);
    if(si.dwPageSize>=si.dwAllocationGranularity || si.dwAllocationGranularity%si.dwPageSize)fail("unsupported layout");
    test(true,si.dwAllocationGranularity,si.dwPageSize);
    test(false,si.dwAllocationGranularity,si.dwPageSize);
#ifdef CANDIDATE_VM_RECEIPTS
    if(receipts!=2)fail("missing library summary");
    mhwi_vm::Report query_control{};
    auto data=reserve(0,si.dwAllocationGranularity,true);
    mhwi_vm::collecting=&query_control;
    for(unsigned i=0;i<9;++i)if(!safetyhook::vm_query(static_cast<uint8_t*>(data)))fail("query control");
    auto bad=safetyhook::vm_query(reinterpret_cast<uint8_t*>(
        reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress)+si.dwPageSize));
    mhwi_vm::collecting=nullptr;
    release(data);
    if(bad || query_control.queries!=10 || query_control.query_failures!=1 || !query_control.last_query_error ||
        query_control.attempts || query_control.regions[7].at!=reinterpret_cast<uintptr_t>(data))fail("query error and truncation");
    std::printf("PASS query control queries=10 retained=8 attempts=0 win32=%u truncated=1\n",query_control.last_query_error);
#endif
    std::puts("PASS two old-library false negatives; both independent data reservations succeeded");
}
