// Exercise the validation control thread in an offline process with no injected renderer.
#define MHWI_RENDER_CANDIDATE
#include "../src/equipment_runtime.cpp"
#include <iostream>
int wmain(int argc,wchar_t** argv){
    if(argc!=2 && argc!=3)return 2;
    if(argc==3 && !LoadLibraryW(argv[2]))return 6;
    output=CreateFileW(argv[1],FILE_APPEND_DATA,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(output==INVALID_HANDLE_VALUE)return 3;
    auto t=CreateThread(nullptr,0,route::validation,nullptr,0,nullptr);if(!t)return 4;
    if(argc==3){
        // The driver exercises finish while a second receipt is still pending.
        auto limit=GetTickCount64()+60000;
        while(GetFileAttributesW(L"test.done")==INVALID_FILE_ATTRIBUTES && GetTickCount64()<limit)Sleep(20);
        return GetFileAttributesW(L"test.done")==INVALID_FILE_ATTRIBUTES?7:0;
    }
    const auto deadline=GetTickCount64()+15000;
    while(!route::finishing && GetTickCount64()<deadline)Sleep(10);
    if(!route::finishing)return 5;
    route::status();std::cout<<"PASS status, capture-unavailable and finish control process"<<std::endl;
    return 0;
}
