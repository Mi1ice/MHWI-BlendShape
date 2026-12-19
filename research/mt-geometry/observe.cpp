// External observer for Steam Build 15539686. No injected code or graphics API calls.
#include "observation.h"
#include <tlhelp32.h>
#include <iostream>

namespace {
using namespace study;
struct Handle {
    HANDLE h;
    ~Handle() { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
constexpr auto game = L"MonsterHunterWorld.exe";
DWORD game_pid() {
    Handle snapshot{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0)};
    PROCESSENTRY32W p{};
    p.dwSize = sizeof(p);
    DWORD pid{};
    for (BOOL ok=Process32FirstW(snapshot.h,&p); ok; ok=Process32NextW(snapshot.h,&p)) {
        if (_wcsicmp(p.szExeFile,game)) continue;
        if (pid) throw std::runtime_error("multiple game processes");
        pid = p.th32ProcessID;
    }
    if (!pid) throw std::runtime_error("MonsterHunterWorld.exe not running");
    return pid;
}

Address checked_base(DWORD pid,HANDLE process,std::filesystem::path& native) {
    Handle snapshot{CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,pid)};
    MODULEENTRY32W m{};
    m.dwSize = sizeof(m);
    wchar_t path[32768]{};
    DWORD length = ARRAYSIZE(path);
    if (!Module32FirstW(snapshot.h,&m) || _wcsicmp(m.szModule,game) ||
        !QueryFullProcessImageNameW(process,0,path,&length) || _wcsicmp(path,m.szExePath))
        throw std::runtime_error("cannot verify game image");
    std::ifstream file(std::filesystem::path(path),std::ios::binary | std::ios::ate);
    if (file.tellg()!=84225952) throw std::runtime_error("unexpected image size");
    std::vector<unsigned char> image(84225952);
    if (!file.seekg(0).read(reinterpret_cast<char*>(image.data()),image.size()) ||
        sha256(image.data(),image.size())!="c2ebbbd2c49f216d484e31a5219bed419eb1e5e7d206d02cba040a3ab79d90ea")
        throw std::runtime_error("unsupported game build");
    native=std::filesystem::path(path).parent_path()/"nativePC";
    return reinterpret_cast<Address>(m.modBaseAddr);
}

struct Reader {
    HANDLE process;
    template<class T> bool operator()(Address addr,T& value) const {
        SIZE_T n{};
        return addr >= 65536 && ReadProcessMemory(process,reinterpret_cast<const void*>(addr),
            &value,sizeof(value),&n) && n == sizeof(value);
    }
};

struct Row { unsigned index, part; Sample sample; };
void poll(Reader read,Address base,unsigned tick,const PackedGeometry& packed,const std::filesystem::path& native) {
    static std::map<Address,size_t> ids;
    static LocalIndex local;
    auto id=[](Address a) -> size_t {
        if (!a) return 0;
        return ids.try_emplace(a,ids.size()+1).first->second;
    };
    // Use the full roster, not the prefix that ends at the master.
    Players before{}, after{};
    if (!discover_players(read,base,true,before)) {
        std::cout << "# tick=" << tick << " roster_unavailable\n";
        return;
    }
    std::vector<Row> rows;
    std::set<Address> seen;
    for (unsigned i=0; i<before.count; ++i) {
        const auto& e=before.entries[i];
        if (!e.registered() || !e.player || !(before.states[i]&14) || !seen.insert(e.player).second) continue;
        const Character actor{{},before.manager,i,e};
        for (unsigned part=0; part<MHWI_EQUIPMENT_SLOTS; ++part) {
            auto s=sample(read,base,actor,part);
            if (s.wear.player) rows.push_back({i,part,std::move(s)});
        }
    }
    for (const auto& row:rows) {
        const auto i=row.index;
        const Character actor{{},before.manager,i,before.entries[i]};
        if (!(sample(read,base,actor,row.part)==row.sample)) {
            std::cout << "# tick=" << tick << " unstable_equipment\n";
            return;
        }
    }
    if (!discover_players(read,base,true,after) || !(before==after)) {
        std::cout << "# tick=" << tick << " unstable_roster\n";
        return;
    }
    std::cout << "# tick=" << tick << " actors=" << seen.size() << " slots=" << rows.size() << '\n';
    for (const auto& row:rows) {
        const auto& w=row.sample.wear;
        const auto& l=row.sample.links;
        auto name=model_path(w);
        const auto source=local.load(native,name);
        const auto [lod,matches]=compare(row.sample,source=="absent" ? packed : local.index);
        const bool shared=l.resource && std::any_of(rows.begin(),rows.end(),[&](const auto& other) {
            return other.sample.wear.player!=w.player && other.sample.links.resource==l.resource;
        });
        if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_./-")!=std::string::npos ||
            name.rfind("pl/",0)!=0) name="unlisted";
        std::cout << tick << ',' << id(w.player) << ',' << row.part << ',' << id(w.owner) << ',' << name
            << ',' << id(w.model) << ',' << id(w.records) << ',' << id(w.source) << ',' << id(l.ib)
            << ',' << id(l.backing) << ',' << id(l.resource) << ',' << l.width << ',' << uint64_t(l.indices)*2
            << ',' << lod << ',' << (source=="absent" ? (packed.digests.count(name) ? "stock" : "unknown") : source)
            << ',' << matches << ',' << shared << '\n';
    }
}
}

int main() try {
    const DWORD pid=game_pid();
    Handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ,FALSE,pid)};
    if (!process.h) throw std::runtime_error("cannot open game for reading");
    std::filesystem::path native;
    const auto base=checked_base(pid,process.h,native);
    PackedGeometry packed;
    std::filesystem::path ignored;
    if (!load_stock_sources(GetModuleHandleW(nullptr),packed,ignored)) throw std::runtime_error("invalid stock index");
    std::cout << "tick,actor,part,owner,path,model,records,source,ib_candidate,backing,resource_candidate,"
                 "vb_bytes,ib_bytes,lod0,reference,metadata_matches,same_resource_other_actor\n";
    for (unsigned tick=0; tick<120; ++tick) {
        DWORD code{};
        if (!GetExitCodeProcess(process.h,&code) || code!=STILL_ACTIVE) break;
        poll({process.h},base,tick,packed,native);
        std::cout.flush();
        if (tick<119) Sleep(500);
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
