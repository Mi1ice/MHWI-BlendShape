    // Queue order of the signal calls is serialized by one drainer per domain.
    // Reentry and concurrent submitters only enqueue; no mutex crosses Signal.
    struct Pending { Flight flight{}; Id value{}; };
    std::array<Pending,16> signals{};
    std::array<bool,2> signaling{};
    Point after(Flight f) {
        if(!f.active || f.queue>=queues.size())return {UINT_MAX,0};
        std::unique_lock held(mutex);
        auto& d=queues[f.queue];
        auto dest=std::find_if(signals.begin(),signals.end(),[](auto& s){return !s.value;});
        if(dest==signals.end() || !d.fence || d.issued>=UINT64_MAX-1){
            stop("queue_signal_unknown");return {UINT_MAX,0};
        }
        const Id own=++d.issued;
        *dest={f,own};
        if(signaling[f.queue])return {f.queue,own}; // obligation stays in flight
        signaling[f.queue]=true;
        for(;;){
            Pending* first=nullptr;
            for(auto& s:signals)if(s.value && s.flight.queue==f.queue && (!first || s.value<first->value))first=&s;
            if(!first)break;
            const auto job=*first;
            held.unlock();
            HRESULT result=d.queue->Signal(d.fence.Get(),job.value);
#ifdef EXP086_SIGNAL_RESULT
            result=EXP086_SIGNAL_RESULT(result);
#endif
            held.lock();
            if(FAILED(result)){stop("queue_signal_unknown");return {UINT_MAX,0};}
            for(auto k:job.flight.keys)if(k.occupancy){
                auto& u=use[k.slot];
                if(u.epoch!=k.occupancy || !u.forwarding){stop("transfer_ambiguous");return {UINT_MAX,0};}
                u.last[f.queue]=job.value;--u.forwarding;
                event("transfer",job.flight.serial,f.queue,k.slot,k.occupancy,job.value);
            }
            *first={};
        }
        signaling[f.queue]=false;
        return {f.queue,own};
    }
