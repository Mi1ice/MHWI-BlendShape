#include "observation.h"
#include "../../runtime/test/player_fixture.h"
#include <iostream>

namespace {
using namespace study;
void check(bool value,const char* reason) {
    if (!value) throw std::runtime_error(reason);
}

void verify_fixture() {
    init_player();
    constexpr Address model=0x400000, source=model+0x2000, backing=0x500000;
    equip(model,"pl/f_equip/test/body/mod/one",{1,0,1});
    put(model+0x100,1024u);
    put(model+0xf0,60u);
    put(model+0x108,Address{0x600000});
    put(source,base+0x354d158);
    put(source+0x5c,1024u);
    put(source+0x60,backing);
    put(backing,base+0x3539948);
    put(backing+0x10,1024u);
    put(backing+0x20,Address{0x700000});
    for (unsigned i=0; i<3; ++i) {
        Record rec{};
        rec[8]=i==1 ? 0 : 1;
        put(model+0x1000+80*i,rec);
    }
    auto read=[](Address addr,auto& value) { return read_value(addr,value); };
    Players roster{};
    check(discover_players(read,base,true,roster),"roster");
    const Character a{{},roster.manager,0,roster.entries[0]};
    auto first=sample(read,base,a,0);
    check(first.links.resource==0x700000 && first.wear.owner==player,"links");
    check(first==sample(read,base,a,0),"repeat");
    auto b=a;
    b.entry.player=0x800000;
    put(b.entry.player,base+0x34a6d18);
    put(b.entry.player+12,static_cast<unsigned char>(2));
    put(b.entry.player+0x126c8,Address{0x900000});
    put(0x900000,base+0x324a830);
    put(0x900060,b.entry.player);
    put(0x9000f0,b.entry.player);
    put(0x900480,model);
    put(b.entry.player+0x2a0,model);
    const auto second=sample(read,base,b,0);
    check(first.wear.owner!=second.wear.owner && second.links==first.links && !(first==second),"shared links");
    put(backing+0x20,Address{0x700100});
    check(!(sample(read,base,a,0)==first),"resource changed");
    put(source+0x5c,1023u);
    const auto mismatch=sample(read,base,a,0);
    check(mismatch.wear.player && !mismatch.links.resource,"width mismatch");
    memory.erase(model+0x1000);
    check(!sample(read,base,a,0).wear.player,"missing records");
    LocalIndex local;
    check(local.load({},"pl/f_equip/../body/mod/one.mod3")=="unsupported_path","unsafe path");
    std::cout << "fixture=pass\n";
}

// Synthetic IA views only. No D3D device, buffer allocation or transfer.
void check_view(const Geometry& g) {
    constexpr UINT64 vb=0x100000000, ib=0x200000000;
    check(g.vb_bytes<=UINT_MAX && g.ib_bytes<=UINT_MAX,"size");
    D3D12_VERTEX_BUFFER_VIEW v{vb,static_cast<UINT>(g.vb_bytes),g.stride};
    D3D12_INDEX_BUFFER_VIEW i{ib,static_cast<UINT>(g.ib_bytes),DXGI_FORMAT_R16_UINT};
    const auto first=g.vertex_data_offset_bytes-uint64_t(g.index_base)*g.stride;
    v.BufferLocation+=first;
    v.SizeInBytes-=static_cast<UINT>(first);
    i.BufferLocation+=2ull*g.first_index;
    i.SizeInBytes-=2*g.first_index;
    const auto view=mhwi::record_view(g,v,i,g.indices,0,0);
    check(view && view->vb_resource==vb && view->ib_resource==ib,"IA reconstruction");
    ++v.StrideInBytes;
    check(!mhwi::record_view(g,v,i,g.indices,0,0),"invalid stride accepted");
}

void stock(const PackedGeometry& packed) {
    std::map<std::pair<uint64_t,uint64_t>,unsigned> sizes;
    std::map<std::pair<std::string,std::string>,std::set<std::string>> fingerprints;
    unsigned models=0, nonordinal=0;
    for (const auto& [id,g]:packed.records) {
        check_view(g);
        if (!id.second) { ++sizes[{g.vb_bytes,g.ib_bytes}]; ++models; }
        fingerprints[{g.positions,g.topology}].insert(id.first);
        if (id.second!=g.record) ++nonordinal;
    }
    unsigned repeated=0, paths=0, cross=0;
    for (const auto& item:sizes) if (item.second>1) { ++repeated; paths+=item.second; }
    for (const auto& item:fingerprints) if (item.second.size()>1) ++cross;
    std::cout << "stock models=" << models << " records=" << packed.records.size()
        << " nonordinal=" << nonordinal << " repeated_size_pairs=" << repeated
        << " models_in_repeated_pairs=" << paths << " cross_path_fingerprints=" << cross << '\n';
}

void files(const std::filesystem::path& native,const PackedGeometry& packed) {
    namespace fs=std::filesystem;
    unsigned models=0,records=0,different=0,stock_shape=0,empty=0;
    LocalIndex local;
    for (const auto& file:fs::recursive_directory_iterator(native/"pl")) {
        if (!file.is_regular_file() || file.path().extension()!=".mod3") continue;
        const auto name=file.path().lexically_relative(native).generic_u8string();
        if (directory_slot(file.path().parent_path().lexically_relative(native).generic_u8string()).empty()) continue;
        check(local.load(native,name)=="local","local reference");
        const auto bytes=read_model(native,name);
        const auto* h=bytes.data();
        check(bytes.size()>=96,"header");
        const auto table=field<uint64_t>(h+72),vb=field<uint64_t>(h+80),ib=field<uint64_t>(h+88);
        const auto count=field<uint16_t>(h+8);
        check(table<=bytes.size() && 80ull*count<=bytes.size()-table,"table");
        Links l{};
        l.width=field<unsigned>(h+24);
        l.indices=field<unsigned>(h+16);
        Sample snapshot{};
        check(name.size()<snapshot.wear.path.size(),"path");
        std::copy(name.begin(),name.end(),snapshot.wear.path.begin());
        snapshot.links=l;
        unsigned ordinal=0, skipped=0;
        for (unsigned i=0; i<count; ++i) {
            Record rec{};
            std::memcpy(rec.data(),h+table+80*i,rec.size());
            retain_metadata(rec);
            snapshot.records.push_back(rec);
            if (!(rec[8]&1)) continue;
            const auto lod=ordinal++;
            if (!field<uint16_t>(rec.data()+2) && !field<unsigned>(rec.data()+32)) {
                ++empty;
                ++skipped;
                std::cout << "excluded_empty=" << name << " lod0=" << lod << " record=" << i << '\n';
                continue;
            }
            const auto g=geometry_at(bytes,lod);
            check(physical(rec,i,g,l),"physical metadata");
            check_view(g);
            mhwi::draw_geometry.clear();
            mhwi::draw_geometry.push_back(g);
            mhwi::VerifiedMeshStream vertex,index;
            mhwi::verify_record_uploads(vertex,h+vb,g.vb_bytes);
            mhwi::verify_record_uploads(index,h+ib,g.ib_bytes);
            check(vertex.record_vertices.count(0) && index.record_indices.count(0),"upload digest");
            const auto it=packed.records.find({name,lod});
            if (it!=packed.records.end() && physical(rec,i,it->second,l)) {
                ++stock_shape;
                if (it->second.positions!=g.positions || it->second.topology!=g.topology) ++different;
            }
            ++records;
        }
        check(compare(snapshot,local.index)==std::make_pair(ordinal,ordinal-skipped),"local reference match");
        std::cout << "file=" << name << " lod0=" << ordinal << '\n';
        ++models;
    }
    std::cout << "local models=" << models << " verified=" << records << " excluded_empty=" << empty
        << " same_metadata=" << stock_shape << " same_metadata_different_digest=" << different << '\n';
}
}

int wmain(int argc,wchar_t** argv) try {
    verify_fixture();
    PackedGeometry packed;
    std::filesystem::path ignored;
    check(load_stock_sources(GetModuleHandleW(nullptr),packed,ignored),"stock index");
    stock(packed);
    if (argc==2) files(argv[1],packed);
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
