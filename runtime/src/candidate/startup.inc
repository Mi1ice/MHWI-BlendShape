// COPY observation is independent of DIRECT observation. Installing new sources requires both.
template<class Queues,class InstallRoute>
bool installSources(Queues& queues,bool present,bool hasSwapchainQueue,bool controlList,InstallRoute installRoute){
    using namespace startup;
    const bool directQueue=present?hr("direct_queue",queues.create(false)):skipped("direct_queue");
    const bool direct=when(directQueue,"direct_submit",[&]{return queues.observe(false);});
    const bool swap=when(direct && hasSwapchainQueue,"swapchain_submit",[&]{return queues.observeSwapchain();});
    const bool copyQueue=hr("copy_queue",queues.create(true));
    const bool copy=when(copyQueue,"copy_submit",[&]{return queues.observe(true);});
    const bool accepts=check("route_accepting",accepting());
    const bool queueHook=when(accepts && direct && (!hasSwapchainQueue || swap) && copy && controlList,
        "create_queue_hook",[&]{return queues.install();});
    return sources=when(queueHook,"route_install",installRoute);
}

void startupStatus(const char* label){
    const auto* why=startup::first.load();
    startup::diagnostic("candidate %s equipment_ready=%d sources=%d control_ready=%d runtime_ready=%d first_failed=%s\n",
        label,int(equipment_reader_ready.load()),int(startup::sources.load()),int(startup::control.load()==1),
        int(runtime_ready.load()),why?why:"none");
}
template<class Pin,class Renderer,class Control>
DWORD runStartup(Pin pin,Renderer render,Control startControl){
    wchar_t v[4];
    verbose=GetEnvironmentVariableW(L"MHWI_CANDIDATE_TRACE",v,4)==1 && v[0]==L'1';
    reuseEnabled=GetEnvironmentVariableW(L"MHWI_CANDIDATE_REUSE",v,4)==1 && v[0]==L'1';
    startup::diagnostic("candidate validation reuse=%d trace=%d\n",int(reuseEnabled.load()),int(verbose.load()));
    // A resident module is required for both renderer callbacks and the independent control worker.
    const bool pinned=startup::check("module_pin",pin());
    const bool renderer=startup::when(pinned,"renderer",render);
    const bool service=startup::when(pinned,"control_service",startControl);
    const bool ready=renderer && service && startup::check("final_route_accepting",accepting()) &&
        equipment_reader_ready && startup::sources && !startup::first.load();
    {
        std::lock_guard lock(state_mutex);
        can_submit_weights=ready;
        runtime_ready.store(ready);
    }
    startupStatus("startup_terminal");
    startup::diagnostic("candidate startup worker_exit=%u\n",ready?0u:1u);
    startup::complete.store(true);
    startup::complete.notify_all();
    return ready?0:1;
}
