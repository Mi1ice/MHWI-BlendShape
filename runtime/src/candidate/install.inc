std::array<SafetyHookMid,7> probes;
bool install(Addr exe) {
    game=exe;
    struct Site {Addr offset;const char* signature;size_t length;void(*fn)(SafetyHookContext&);};
    const Site sites[]={
        {0x2262cde,"\x48\x8b\xd3\x48\x8b\x0d\x60\x9c\xe8\x02",10,load},
        {0x2262d81,"\x48\x8b\xd3\x48\x8b\x0d",6,indexStored},
        {0x2261904,"\x48\x8b\x8b\x10\x01\x00\x00\x48\x8b\x74\x24\x50",12,unload},
        {0x229330c,"\x8b\x83\x08\xf2\x01\x00\x83\xe0",8,advance},
        {0x222e937,"\x41\x0f\xb7\x47\x06\x4c\x8b\xc3",8,selectRecord},
        {0x222ec5e,"\x48\x8b\x9d\xb0\x00\x00\x00\x0f",8,leave},
        {0x259d7f0,"\x8b\x57\x40\x4c\x8b\x11\xc7\x44",8,drawSite}};
    for(auto& x:sites) if(std::memcmp(reinterpret_cast<const void*>(game+x.offset),x.signature,x.length)){
        log("unsupported site=%llx",x.offset);return false;}
    if (!d1_lineage::install()) return false;
    for(size_t i=0;i<std::size(sites);++i){
        probes[i]=safetyhook::create_mid(reinterpret_cast<void*>(game+sites[i].offset),sites[i].fn);
        if(!probes[i]) {log("unavailable site=%llx",sites[i].offset);return false;}
    }
    startValidation();d1_lineage::begin();return true;
}
