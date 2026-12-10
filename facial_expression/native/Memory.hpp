#pragma once
#include <Windows.h>
#include <bcrypt.h>
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace facial_expression::native {
// SEH stays in a leaf with no C++ objects requiring unwinding. All game memory is read-only.
inline bool Copy(uintptr_t at, void* out, size_t bytes) {
    if (at<0x10000 || bytes>65536 || at>0x7fffffffffffULL-bytes) return false;
    __try { std::memcpy(out,reinterpret_cast<const void*>(at),bytes); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template<class T> bool Read(uintptr_t at, T& value) { return Copy(at,&value,sizeof(value)); }
template<class T> T Value(uintptr_t at) { T value{}; Read(at,value); return value; }
inline uintptr_t Ptr(uintptr_t at) { return Value<uintptr_t>(at); }
inline std::string Hash(const void* bytes, size_t size) {
    if (size>0xFFFFFFFFu) return {};
    std::array<unsigned char,32> digest{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,
        const_cast<PUCHAR>(static_cast<const unsigned char*>(bytes)),static_cast<ULONG>(size),digest.data(),32)<0) return {};
    constexpr char hex[]="0123456789abcdef"; std::string result;
    for (auto b:digest) { result+=hex[b>>4]; result+=hex[b&15]; }
    return result;
}
inline bool HexEqual(uintptr_t at, const char* hex) {
    const size_t n=std::strlen(hex)/2; if (n>512) return false;
    std::array<unsigned char,512> raw{}; if (!Copy(at,raw.data(),n)) return false;
    constexpr char digits[]="0123456789abcdef";
    for (size_t i=0;i<n;++i) if (digits[raw[i]>>4]!=hex[2*i] || digits[raw[i]&15]!=hex[2*i+1]) return false;
    return true;
}
inline bool Path(uintptr_t at,const char* expected) {
    std::array<char,80> text{}; if (!Copy(at,text.data(),text.size()) || !std::memchr(text.data(),0,text.size())) return false;
    for (auto& c:text) if (c=='\\') c='/';
    return std::strcmp(text.data(),expected)==0;
}
inline bool Type(uintptr_t object, uintptr_t image, const char* expected) {
    constexpr uintptr_t imageSize=89993216;
    const auto inside=[&](uintptr_t p,size_t n) { return p>=image && p<=image+imageSize-n; };
    const auto vt=Ptr(object); if (!inside(vt,40)) return false;
    const auto getter=Ptr(vt+32); if (!inside(getter,8)) return false;
    std::array<unsigned char,8> code{}; if (!Read(getter,code) || code[0]!=0x48 || code[1]!=0x8D || code[2]!=5 || code[7]!=0xC3) return false;
    int32_t displacement=0; std::memcpy(&displacement,code.data()+3,4);
    const auto dti=getter+7+displacement; if (!inside(dti,16)) return false;
    const auto name=Ptr(dti+8); if (!inside(name,96)) return false;
    std::array<char,96> text{}; return Read(name,text) && std::memchr(text.data(),0,text.size()) && std::strcmp(text.data(),expected)==0;
}
}
