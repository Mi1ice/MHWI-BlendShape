// Loaded explicitly by the offline control host only. No renderer or capture writer.
#include <renderdoc_app.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <cstring>

namespace {
uint32_t count=3; // Pre-existing capture indices must be skipped.
void RENDERDOC_CC trigger(uint32_t frames){
    std::ofstream("triggers.log",std::ios::app)<<frames<<"\n";count+=frames;
}
uint32_t RENDERDOC_CC captures(){return count;}
uint32_t RENDERDOC_CC capture(uint32_t index,char* file,uint32_t* length,uint64_t* time){
    if(index>=count)return 0;
    auto path=std::filesystem::absolute("frame-"+std::to_string(index)+".rdc").u8string();
    if(length)*length=uint32_t(path.size()+1);
    if(file)std::memcpy(file,path.c_str(),path.size()+1);
    if(time)*time=100+index;
    return 1;
}
}
extern "C" __declspec(dllexport) int RENDERDOC_CC RENDERDOC_GetAPI(RENDERDOC_Version version,void** result){
    static RENDERDOC_API_1_1_0 api{};
    if(version!=eRENDERDOC_API_Version_1_1_0)return 0;
    api.TriggerMultiFrameCapture=trigger;api.GetNumCaptures=captures;api.GetCapture=capture;
    *result=&api;return 1;
}
