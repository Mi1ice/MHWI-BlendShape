#pragma once
#include <cstdint>
#include <cstddef>

// Observations only. No heap allocation, OS calls, formatting or file IO here.
namespace mhwi_vm {
struct Region { uintptr_t at,base,allocation; size_t size; unsigned state,error; };
struct Attempt { uintptr_t at,result; size_t size; unsigned error; };
struct Report {
    uintptr_t target{},result{}; size_t size{},distance{},granularity{},anchors{};
    unsigned queries{},legal_attempts{},attempts{},query_failures{},allocation_failures{},last_query_error{},last_allocation_error{};
    Region last{},regions[8]{}; Attempt requests[8]{};
    void query(Region r) {
        last=r;
        if(queries<8)regions[queries]=r;
        ++queries;
        if(r.error){++query_failures;last_query_error=r.error;}
    }
    void attempt(Attempt a,bool free_region){
        if(attempts<8)requests[attempts]=a;
        ++attempts;
        if(free_region && granularity && a.at%granularity==0 && a.at>=last.base &&
            a.at-last.base<=last.size && a.size<=last.size-(a.at-last.base))++legal_attempts;
        if(!a.result){++allocation_failures;last_allocation_error=a.error;}
    }
};
inline thread_local Report* collecting{};
inline void (*report)(const Report&,const char*) noexcept{};
inline void (*prepared)(void*,const char*,const void*,size_t) noexcept{};
}
