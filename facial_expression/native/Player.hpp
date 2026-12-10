#pragma once
#include "Memory.hpp"

namespace facial_expression::native {
struct Selection {
    uintptr_t root=0, record=0, player=0;
    unsigned index=0;
    std::array<unsigned char,24> entry{};
    bool operator==(const Selection&) const = default;
};
// The first matching entry is authoritative, even when its player is inactive.
template<class Reader> bool Select(Reader read, uintptr_t image, Selection& out) {
    Selection s;
    if (!read(image+0x500ECA0,&s.root,8) || !s.root) return false;
    uintptr_t vt=0; if (!read(s.root,&vt,8) || vt!=image+0x33FE5B0) return false;
    if (!read(s.root+0xAE40,&s.record,8) || !s.record) return false;
    for (unsigned i=0;i<24;++i) {
        if (!read(s.root+0x48+i*0x740,s.entry.data(),24)) return false;
        uintptr_t record=0; int32_t first=0,second=0;
        std::memcpy(&record,s.entry.data(),8); std::memcpy(&first,s.entry.data()+8,4); std::memcpy(&second,s.entry.data()+12,4);
        if ((first<0 && second<0) || record!=s.record) continue;
        std::memcpy(&s.player,s.entry.data()+16,8); unsigned char flags=0;
        if (!s.player || !read(s.player,&vt,8) || vt!=image+0x34A6D18 || !read(s.player+12,&flags,1) || !(flags&0xE)) return false;
        s.index=i; out=s; return true;
    }
    return false;
}
}
