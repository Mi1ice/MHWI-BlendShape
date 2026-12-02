// Both decoders must reject these data bytes before either can install a hook.
#include <safetyhook.hpp>
#include <array>
#include <cstdio>
#include <cstring>
#include <windows.h>

using Error=safetyhook::InlineHook::Error;
struct Receipt{const char* path;void* target;Error error;};
static std::array<Receipt,2> records{};
static unsigned total{};
extern "C" void mhwi_attempt_result(const char* path,void* target,const Error* error) noexcept{
    if(error && total<records.size())records[total]={path,target,*error};
    ++total;
}
int main(){
    std::array<unsigned char,64> input;
    input.fill(0x66); // no opcode within the architectural instruction-length limit
    auto original=input;
    MEMORY_BASIC_INFORMATION m{};
    if(!VirtualQuery(input.data(),&m,sizeof(m)) || m.Protect!=PAGE_READWRITE)return 2;
    auto result=safetyhook::InlineHook::create(static_cast<void*>(input.data()),static_cast<void*>(input.data()+32),
        safetyhook::InlineHook::StartDisabled);
    if(result || result.error().type!=Error::FAILED_TO_DECODE_INSTRUCTION || total!=2 || input!=original)return 3;
    for(unsigned i=0;i<2;++i){
        const auto& r=records[i];
        #ifdef INJECT_FIRST_ALLOCATION_ERROR
        if(i==0){
            if(std::strcmp(r.path,"E9") || r.target!=input.data() || r.error.type!=Error::BAD_ALLOCATION ||
               r.error.allocator_error!=safetyhook::Allocator::Error::BAD_VIRTUAL_ALLOC)return 5;
            std::printf("E9 injected inline=%u allocator=%u input_unchanged=1 executable=0\n",
                unsigned(r.error.type),unsigned(r.error.allocator_error));
            continue;
        }
#endif
        if(std::strcmp(r.path,i?"FF":"E9") || r.target!=input.data() ||
           r.error.type!=Error::FAILED_TO_DECODE_INSTRUCTION || r.error.ip!=input.data())return 4;
        std::printf("%s returned inline=%u input_unchanged=1 executable=0\n",r.path,unsigned(r.error.type));
    }
    std::puts("PASS separately retained E9 and FF errors; no installed hook or executed fixture");
}
