// Keep the first failing site and the library's typed error. The easy API discards it.
struct GameSites {
    bool matches(const char* step,Addr rva,const char* expected,size_t length) const {
        unsigned char actual[16];
        if(length>sizeof(actual))return startup::check(step,false);
        SIZE_T count{};
        if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(game+rva),actual,length,&count)){
            const auto error=GetLastError();
            startup::diagnostic("candidate startup unreadable site=%llx step=%s win32=%lu expected=%s bytes_read=%zu\n",
                rva,step,error,startup::hex(expected,length).c_str(),count);
            return startup::check(step,false);
        }
        return count==length ? startup::signature(step,rva,expected,actual,length) : startup::check(step,false);
    }
    auto create(Addr rva,safetyhook::MidHookFn fn) const {
        auto h=SafetyHookMid::create(reinterpret_cast<void*>(game+rva),fn);
        if(h)startup::diagnostic("candidate hook installed site=%llx enabled=%d saved_bytes=%zu\n",rva,int(h->enabled()),h->original_bytes().size());
        return h;
    }
};
template<class Sites>
bool installMid(Sites& sites,const char* step,Addr rva,safetyhook::MidHookFn fn,SafetyHookMid& dest){
    auto result=sites.create(rva,fn);
    if(!result){
        const auto& error=result.error();
        startup::diagnostic("candidate startup unavailable site=%llx step=%s safetyhook_mid=%u\n",rva,step,unsigned(error.type));
        if(error.type==SafetyHookMid::Error::BAD_ALLOCATION)
            startup::diagnostic("candidate startup safetyhook_allocator=%u\n",unsigned(error.allocator_error));
        else{
            const auto& e=error.inline_hook_error;
            if(e.type==safetyhook::InlineHook::Error::BAD_ALLOCATION)
                startup::diagnostic("candidate startup safetyhook_inline=%u safetyhook_allocator=%u\n",unsigned(e.type),unsigned(e.allocator_error));
            else startup::diagnostic("candidate startup safetyhook_inline=%u ip=%p\n",unsigned(e.type),static_cast<void*>(e.ip));
        }
        return startup::check(step,false);
    }
    dest=std::move(*result);
    return true;
}
