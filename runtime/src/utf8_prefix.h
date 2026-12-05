#pragma once
#include <string_view>
#include <cstring>
#include <windows.h>

namespace mhwi {
// Largest complete prefix of UTF-8 text that fits in the byte limit.
inline size_t utf8_prefix(std::string_view value, size_t limit) noexcept {
    if (value.size() <= limit) return value.size();
    while (limit && (static_cast<unsigned char>(value[limit]) & 0xc0) == 0x80) --limit;
    return limit;
}
// Parser and OS exceptions can also contain bytes that were never valid UTF-8.
inline void sanitize_utf8(char* bytes, size_t size) noexcept {
    for (size_t i=0; i<size;) {
        const auto first=static_cast<unsigned char>(bytes[i]);
        if (first<0x80) { ++i; continue; }
        const int count=first<0xc2 ? 0 : first<0xe0 ? 2 : first<0xf0 ? 3 : first<=0xf4 ? 4 : 0;
        if (count && static_cast<size_t>(count)<=size-i &&
            MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes+i,count,nullptr,0)>0)
            i+=count;
        else bytes[i++]='?';
    }
}
template<size_t N> void copy_utf8_prefix(char (&buffer)[N], std::string_view text) noexcept {
    const auto length=utf8_prefix(text,N-1);
    std::memcpy(buffer,text.data(),length);
    sanitize_utf8(buffer,length);
    buffer[length]=0;
}
}
