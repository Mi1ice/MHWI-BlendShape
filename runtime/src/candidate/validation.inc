bool accepting(){return !halted && !finishing && !d1_lineage::faulted;}
void status(){
    unsigned active=0;bool complete=true;
    for(size_t i=0;i<sessions.size();++i)if(auto s=sessions[i].load()){
        ++active;
        auto snap=s->pool.closeout();
        log("candidate session=%zu part=%u lod=%u wear=%llu load=%llu writes=%zu rewrites=%zu work=%u recordings=%u forward=%u upload_last=%llu upload_done=%llu q0_last=%llu q0_done=%llu q1_last=%llu q1_done=%llu complete=%d\n",
            i,s->target.first,s->target.second,s->id.wear,s->id.load,snap.writes,snap.rewrites,snap.work,snap.recordings,snap.forward,
            snap.uploadLast,snap.uploadDone,snap.last[0],snap.done[0],snap.last[1],snap.done[1],int(snap.complete));
        complete&=snap.complete;
    }
    log("candidate status gen=%llu sessions=%u changed=%llu native_tickets=%llu halted=%d lineage_fault=%d finishing=%d observed_resources_complete=%d\n",
        generationSeen.load(),active,draws.load(),nativeTickets.load(),int(halted.load()),int(d1_lineage::faulted.load()),int(finishing.load()),int(complete));
}
DWORD WINAPI validation(void*){
    const wchar_t* names[]={L"status",L"capture",L"finish"};HANDLE events[3]{};
    for(unsigned i=0;i<3;++i){wchar_t name[128];swprintf_s(name,L"Local\\MHWI-Candidate-%lu-%s",GetCurrentProcessId(),names[i]);
        events[i]=CreateEventW(nullptr,FALSE,FALSE,name);if(!events[i]){log("candidate validation unavailable\n");return 1;}}
    uint64_t deadline{};
#ifdef MHWI_CAPTURE_API
    RENDERDOC_API_1_1_0* api{};uint32_t first{};
#endif
    for(;;){
        auto idx=WaitForMultipleObjects(3,events,FALSE,(finishing || deadline)?1000:INFINITE);
        if(idx==WAIT_OBJECT_0+2)finishing=true;
        else if(idx==WAIT_OBJECT_0+1){
            bool issued=false;
#ifdef MHWI_CAPTURE_API
            auto mod=GetModuleHandleW(L"renderdoc.dll");auto get=mod?(pRENDERDOC_GetAPI)GetProcAddress(mod,"RENDERDOC_GetAPI"):nullptr;

            if(get && get(eRENDERDOC_API_Version_1_1_0,(void**)&api)==1 && api && !deadline){first=api->GetNumCaptures();api->TriggerMultiFrameCapture(2);deadline=GetTickCount64()+30000;issued=true;}
#endif
            log("candidate capture requested=%d frames=2\n",int(issued));
        }else if(idx!=WAIT_OBJECT_0 && idx!=WAIT_TIMEOUT)return 1;
#ifdef MHWI_CAPTURE_API
        if(deadline && api && api->GetNumCaptures()>first){
            char path[4096];uint32_t len=sizeof(path);uint64_t timestamp{};
            if(api->GetCapture(first,path,&len,&timestamp) && len && GetFileAttributesA(path)!=INVALID_FILE_ATTRIBUTES){
                log("candidate capture saved index=%u time=%llu path=%.350s\n",first,timestamp,path);deadline=0;
            }
        }
#endif
        if(deadline && GetTickCount64()>=deadline){log("candidate capture no_file_receipt\n");deadline=0;}
        status();
    }
}
void startValidation(){
    wchar_t v[4];verbose=GetEnvironmentVariableW(L"MHWI_CANDIDATE_TRACE",v,4)==1 && v[0]==L'1';
    reuseEnabled=GetEnvironmentVariableW(L"MHWI_CANDIDATE_REUSE",v,4)==1 && v[0]==L'1';
    log("candidate validation reuse=%d trace=%d\n",int(reuseEnabled.load()),int(verbose.load()));
    auto thread=CreateThread(nullptr,0,validation,nullptr,0,nullptr);if(thread)CloseHandle(thread);
}
