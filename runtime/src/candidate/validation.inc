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
struct CaptureRequest {
    static constexpr uint32_t expected=2;
    uint64_t deadline{};
#ifdef MHWI_CAPTURE_API
    RENDERDOC_API_1_1_0* api{};
    uint32_t first{};
    std::array<std::string,expected> paths{};
    std::string savedFile(uint32_t index,uint64_t& timestamp) const{
        uint32_t len{};
        if(!api->GetCapture(index,nullptr,&len,nullptr) || !len || len>4*32768)return {};
        std::string path(size_t(len)+1,'\0');
        if(!api->GetCapture(index,path.data(),&len,&timestamp))return {};
        path.resize(std::strlen(path.c_str()));
        std::error_code error;
        if(!std::filesystem::is_regular_file(std::filesystem::u8path(path),error))return {};
        return path;
    }
#endif
    void start(){
        if(deadline){log("candidate capture requested=0 frames=%u reason=in_flight\n",expected);return;}
#ifdef MHWI_CAPTURE_API
        auto mod=GetModuleHandleW(L"renderdoc.dll");auto get=mod?(pRENDERDOC_GetAPI)GetProcAddress(mod,"RENDERDOC_GetAPI"):nullptr;
        if(get && get(eRENDERDOC_API_Version_1_1_0,(void**)&api)==1 && api){
            first=api->GetNumCaptures();paths={};api->TriggerMultiFrameCapture(expected);deadline=GetTickCount64()+30000;
        }
#endif
        log("candidate capture requested=%d frames=%u\n",int(deadline!=0),expected);
    }
    void poll(){
#ifdef MHWI_CAPTURE_API
        if(!deadline)return;
        const auto count=api->GetNumCaptures();
        unsigned received=0;std::string missing;
        for(unsigned i=0;i<expected;++i){
            const auto index=uint64_t(first)+i;
            if(paths[i].empty() && index<count){
                uint64_t timestamp{};auto path=savedFile(uint32_t(index),timestamp);
                if(!path.empty() && std::find(paths.begin(),paths.end(),path)==paths.end()){
                    paths[i]=path;
                    // One write preserves the full UTF-8 path in the shared observer log.
                    const auto line="candidate capture saved index="+std::to_string(index)+" time="+
                        std::to_string(timestamp)+" path="+path+"\n";
                    DWORD written{};WriteFile(output.load(),line.data(),DWORD(line.size()),&written,nullptr);
                }
            }
            if(!paths[i].empty())++received;
            else{if(!missing.empty())missing+=',';missing+=std::to_string(index);}
        }
        if(received==expected){log("candidate capture complete first=%u received=%u/%u\n",first,received,expected);deadline=0;}
        else if(GetTickCount64()>=deadline){
            log("candidate capture timeout first=%u received=%u/%u missing_indices=%s\n",first,received,expected,missing.c_str());deadline=0;
        }else log("candidate capture pending first=%u received=%u/%u\n",first,received,expected);
#endif
    }
};
DWORD WINAPI validation(void*){
    const wchar_t* names[]={L"status",L"capture",L"finish"};HANDLE events[3]{};
    for(unsigned i=0;i<3;++i){wchar_t name[128];swprintf_s(name,L"Local\\MHWI-Candidate-%lu-%s",GetCurrentProcessId(),names[i]);
        events[i]=CreateEventW(nullptr,FALSE,FALSE,name);if(!events[i]){log("candidate validation unavailable\n");return 1;}}
    CaptureRequest request;
    for(;;){
        auto idx=WaitForMultipleObjects(3,events,FALSE,(finishing || request.deadline)?1000:INFINITE);
        if(idx==WAIT_OBJECT_0+2)finishing=true;
        else if(idx==WAIT_OBJECT_0+1)request.start();
        else if(idx==WAIT_OBJECT_0)log("candidate status requested\n");
        else if(idx!=WAIT_TIMEOUT)return 1;
        request.poll();
        status();
    }
}
void startValidation(){
    wchar_t v[4];verbose=GetEnvironmentVariableW(L"MHWI_CANDIDATE_TRACE",v,4)==1 && v[0]==L'1';
    reuseEnabled=GetEnvironmentVariableW(L"MHWI_CANDIDATE_REUSE",v,4)==1 && v[0]==L'1';
    log("candidate validation reuse=%d trace=%d\n",int(reuseEnabled.load()),int(verbose.load()));
    auto thread=CreateThread(nullptr,0,validation,nullptr,0,nullptr);if(thread)CloseHandle(thread);
}
