// The device/list/queue setup, source dependency chain, site loops, control service and
// final publication run the DLL's startup implementation. Only game inputs and named faults are supplied.
#include <windows.h>
#include <dxgi1_4.h>
#include <map>
#include "../src/equipped_slot.h"
namespace player {
#include "player_fixture.h"
}
// Supply the player's recorded field reads. Other reads use the native function.
static BOOL WINAPI fixtureRead(HANDLE process,LPCVOID address,LPVOID out,SIZE_T length,SIZE_T* count){
    auto it=player::memory.find(reinterpret_cast<uintptr_t>(address));
    if(it==player::memory.end())return ReadProcessMemory(process,address,out,length,count);
    if(it->second.size()!=length)return FALSE;
    std::memcpy(out,it->second.data(),length);*count=length;return TRUE;
}
#define ReadProcessMemory fixtureRead
#define MHWI_RENDER_CANDIDATE
#include "../src/equipment_runtime.cpp"
#undef ReadProcessMemory
#include <iostream>

namespace {
std::wstring fault;
bool calledCopySubmit{},calledQueueHook{};
struct Queues : QueueObservers {
    HRESULT create(bool copy){
        if(copy && (fault==L"copy_queue" || fault==L"copy_and_control"))return E_OUTOFMEMORY;
        return QueueObservers::create(copy);
    }
    bool observe(bool copy){
        if(!copy && fault==L"direct_submit")return false;
        if(copy){calledCopySubmit=true;if(fault==L"copy_submit")return false;}
        return QueueObservers::observe(copy);
    }
    bool observeSwapchain(){return fault!=L"swapchain_submit" && QueueObservers::observeSwapchain();}
    bool install(){calledQueueHook=true;return fault!=L"create_queue_hook" && QueueObservers::install();}
};
struct Sites {
    unsigned signatures{},hooks{};
    bool matches(const char* step,uintptr_t rva,const char* bytes,size_t n){
        ++signatures;
        std::string actual(bytes,n);
        if(fault==L"lineage_signature" && rva==0x23c9e48)actual[0]^=1;
        return startup::signature(step,rva,bytes,actual.data(),n);
    }
    std::expected<SafetyHookMid,SafetyHookMid::Error> create(uintptr_t rva,safetyhook::MidHookFn){
        ++hooks;
        if(fault==L"lineage_hook" && rva==0x23c9e48)
            return std::unexpected(SafetyHookMid::Error::bad_inline_hook(
                safetyhook::InlineHook::Error::failed_to_decode_instruction(reinterpret_cast<uint8_t*>(rva))));
        return SafetyHookMid{}; // The game instruction stream is absent.
    }
};
struct FixtureControl : route::ControlSystem {
    static HANDLE thread(LPTHREAD_START_ROUTINE run){
        if(fault==L"control_thread"){SetLastError(ERROR_NOT_ENOUGH_MEMORY);return nullptr;}
        return ControlSystem::thread(run);
    }
};
std::wstring eventName(const wchar_t* action){
    return L"Local\\MHWI-Candidate-"+std::to_wstring(GetCurrentProcessId())+L"-"+action;
}
void require(bool ok,const char* why){if(!ok){std::cerr<<"FAIL "<<why<<std::endl;std::exit(20);}}
void checkHR(HRESULT hr){if(FAILED(hr)){std::cerr<<"fixture HRESULT "<<std::hex<<hr<<std::endl;std::exit(21);}}
constexpr char model[]="pl\\f_equip\\pl014_0000\\body\\mod\\f_body014_0000";
void loadFixture(){
    if(fault==L"route_accepting")route::stop("fixture_stopped");
    player::init_player();player::equip(0x400000,model,{1});
    if(fault==L"weight_data")return;
    mhwi::equipment::Submesh shape{};shape.slot="body";shape.keys.resize(1);
    register_equipment_file({},std::move(shape),{mhwi::equipment::normalized_model_path(model),0});
}
}
int wmain(int argc,wchar_t** argv){
    const bool test=argc==4 && std::wstring_view(argv[2])==L"--startup";
    if(!test && argc!=2 && argc!=3)return 2;
    if(test)fault=argv[3];
    if(!test && argc==3 && !LoadLibraryW(argv[2]))return 6;
    output=CreateFileW(argv[1],FILE_APPEND_DATA,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(output==INVALID_HANDLE_VALUE)return 3;
    SetEnvironmentVariableW(L"MHWI_CANDIDATE_TRACE",L"0");
    // A differently typed named object makes the real CreateEventW fail with ERROR_INVALID_HANDLE.
    HANDLE collision{};
    for(const auto* cmd:{L"status",L"capture",L"finish"})
        if(fault==std::wstring(L"control_event_")+cmd || (fault==L"copy_and_control" && std::wstring_view(cmd)==L"finish"))
            collision=CreateMutexW(nullptr,FALSE,eventName(cmd).c_str());
    ComPtr<IDXGIFactory4> factory;ComPtr<IDXGIAdapter1> warp;ComPtr<ID3D12Device> device;
    checkHR(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));checkHR(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
    checkHR(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)));
    ComPtr<Queue> queue;D3D12_COMMAND_QUEUE_DESC queueDesc{};
    checkHR(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue)));
    DXGI_SWAP_CHAIN_DESC1 desc{};desc.Width=desc.Height=16;desc.BufferCount=2;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=1;desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> chain;checkHR(factory->CreateSwapChainForComposition(queue.Get(),&desc,nullptr,&chain));
    Sites sites;
    const auto code=route::runStartup([]{return true;},[&]{
        return initializeDevice<Queues>(device,chain.Get(),fault==L"swapchain_submit"?queue:ComPtr<Queue>{},player::base,sites,loadFixture)==0;
    },[]{return route::startValidation<FixtureControl>();});
    bool ready=fault.empty() || fault==L"ok";
    require((code==0)==ready && runtime_ready==ready && can_submit_weights==ready,"startup exit/readiness");
    MHWI_EquipmentInfo info{};
    require(MHWI_EquipmentAt(MHWI_BODY,&info)!=0,"equipment query");
    if(fault!=L"weight_data"){
        uint32_t keys{};
        require(MHWI_EquipmentMesh(info.generation,0,&keys) && keys==1,"valid selected key");
        require((MHWI_SetEquipmentKey(info.generation,0,0,.5f)!=0)==ready,"public weight gate");
        float value{};require(MHWI_GetEquipmentKeyWeight(info.generation,0,0,&value) && value==(ready?.5f:0.f),"weight readback");
    }
    if(test){
        bool control=fault!=L"control_thread" && !collision;
        if(collision)CloseHandle(collision);
        for(const auto* cmd:{L"status",L"capture",L"finish"}){
            auto ev=OpenEventW(EVENT_MODIFY_STATE,FALSE,eventName(cmd).c_str());
            require((ev!=nullptr)==control,"event availability/partial cleanup");
            if(ev){if(std::wstring_view(cmd)==L"status")require(SetEvent(ev),"signal status");CloseHandle(ev);}
        }
        if(control){
            auto limit=GetTickCount64()+5000;
            for(;;){
                std::ifstream f(argv[1]);std::string logText((std::istreambuf_iterator<char>(f)),{});
                if(logText.find("candidate startup_status ")!=std::string::npos)break;
                require(GetTickCount64()<limit,"status response");Sleep(10);
            }
        }
        std::cout<<"worker_exit="<<code<<" copy_submit_called="<<calledCopySubmit<<" queue_hook_called="<<calledQueueHook
                 <<" signatures="<<sites.signatures<<" hooks="<<sites.hooks<<std::endl;
        return int(code);
    }
    if(argc==3){
        const auto limit=GetTickCount64()+60000;
        while(GetFileAttributesW(L"test.done")==INVALID_FILE_ATTRIBUTES && GetTickCount64()<limit)Sleep(20);
        return GetFileAttributesW(L"test.done")==INVALID_FILE_ATTRIBUTES?7:0;
    }
    const auto limit=GetTickCount64()+15000;
    while(!route::finishing && GetTickCount64()<limit)Sleep(10);
    return route::finishing?0:5;
}
