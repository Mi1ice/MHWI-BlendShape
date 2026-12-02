// One startup worker per process. The first failed step survives later dependent failures.
namespace startup {
std::atomic<const char*> first{};
std::atomic<bool> sources{}, complete{};
std::atomic<int> control{}; // 0 starting, 1 servicing events, -1 unavailable

template<class... Args> void diagnostic(const char* format, Args... args) {
    if(output.load()!=INVALID_HANDLE_VALUE){log(format,args...);return;}
    char line[512];
    _snprintf_s(line,sizeof(line),_TRUNCATE,format,args...);
    OutputDebugStringA(line);
}
bool check(const char* step,bool ok) {
    if(!ok){const char* none=nullptr;first.compare_exchange_strong(none,step);}
    diagnostic("candidate startup step=%s result=%s\n",step,ok?"ok":"failed");
    return ok;
}
bool hr(const char* step,HRESULT value) {
    diagnostic("candidate startup step=%s hr=0x%08lx\n",step,static_cast<unsigned long>(value));
    return check(step,SUCCEEDED(value));
}
bool skipped(const char* step){
    diagnostic("candidate startup step=%s result=skipped\n",step);
    return false;
}
template<class F> bool when(bool enabled,const char* step,F action){
    return enabled?check(step,action()):skipped(step);
}
void win32(const char* operation,DWORD error){
    diagnostic("candidate startup operation=%s win32=%lu\n",operation,error);
}
std::string hex(const void* data,size_t length){
    constexpr char digits[]="0123456789abcdef";
    std::string result;
    const auto* bytes=static_cast<const unsigned char*>(data);
    for(size_t i=0;i<length;++i){result+=digits[bytes[i]>>4];result+=digits[bytes[i]&15];}
    return result;
}
bool signature(const char* step,uintptr_t rva,const void* expected,const void* actual,size_t length){
    if(std::memcmp(actual,expected,length)==0)return true;
    diagnostic("candidate startup unsupported site=%llx step=%s expected=%s actual=%s\n",
        rva,step,hex(expected,length).c_str(),hex(actual,length).c_str());
    return check(step,false);
}
}
