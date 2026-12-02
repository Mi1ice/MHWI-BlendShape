namespace {
void report_reservation(const mhwi_vm::Report& r,const char* reason) noexcept {
    startup::diagnostic("candidate near target=%llx size=%zu distance=%zu anchors=%zu granularity=%zu queries=%u checked_legal=%u attempts=%u query_failures=%u allocation_failures=%u result=%llx library_result=%s truncated=%u\n",
        r.target,r.size,r.distance,r.anchors,r.granularity,r.queries,r.legal_attempts,r.attempts,r.query_failures,r.allocation_failures,r.result,reason,
        unsigned(r.queries>8 || r.attempts>8));
    if(r.query_failures)startup::diagnostic("candidate near last_query_win32=%u\n",r.last_query_error);
    if(r.allocation_failures)startup::diagnostic("candidate near last_alloc_win32=%u\n",r.last_allocation_error);
    for(unsigned i=0;i<r.queries && i<8;++i){
        const auto& q=r.regions[i];
        if(q.error)startup::diagnostic("candidate near query=%u at=%llx win32=%u\n",i,q.at,q.error);
        else startup::diagnostic("candidate near query=%u at=%llx base=%llx allocation_base=%llx region_size=%zu state=%x\n",
            i,q.at,q.base,q.allocation,q.size,q.state);
    }
    for(unsigned i=0;i<r.attempts && i<8;++i){
        const auto& a=r.requests[i];
        if(a.result)startup::diagnostic("candidate near allocation=%u at=%llx size=%zu result=%llx\n",i,a.at,a.size,a.result);
        else startup::diagnostic("candidate near allocation=%u at=%llx size=%zu win32=%u\n",i,a.at,a.size,a.error);
    }
}
void report_prepared(void* target,const char* mode,const void* trampoline,size_t saved) noexcept {
    startup::diagnostic("candidate hook prepared target=%p mode=%s trampoline=%p saved_bytes=%zu\n",target,mode,trampoline,saved);
}
const bool reservation_report_registered=[]{
    mhwi_vm::report=report_reservation;
    mhwi_vm::prepared=report_prepared;
    return true;
}();
}
