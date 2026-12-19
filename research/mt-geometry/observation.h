#pragma once
#include "../../runtime/src/equipped_slot.h"
#include "../../runtime/src/mesh_upload.h"

namespace study {
using namespace mhwi::equipment;

// These fields come from the candidate's load-time checks. Test them again at wear time.
struct Links {
    Address ib{}, backing{}, resource{};
    unsigned width{}, indices{};
    bool operator==(const Links& b) const {
        return ib == b.ib && backing == b.backing && resource == b.resource &&
            width == b.width && indices == b.indices;
    }
};

template<class Read> bool read_links(Read read, Address base, const EquippedSlotSnapshot& s, Links& out) {
    Address table{};
    unsigned width{};
    Links l{};
    if (!read(s.model + 0x100, l.width) || !l.width ||
        !read(s.model + 0xf0, l.indices) || !l.indices ||
        !read(s.model + 0x108, l.ib) || !l.ib ||
        !read(s.source, table) || table != base + 0x354d158 ||
        !read(s.source + 0x5c, width) || width != l.width ||
        !read(s.source + 0x60, l.backing) || !l.backing ||
        !read(l.backing, table) || table != base + 0x3539948 ||
        !read(l.backing + 0x10, width) || width != l.width ||
        !read(l.backing + 0x20, l.resource) || !l.resource) return false;
    out = l; // Opaque pointer only. No COM calls and no assumption about GPU VA.
    return true;
}

using Record = std::array<unsigned char,80>;
// Compare only the static fields used by the candidate, not renderer bookkeeping.
inline void retain_metadata(Record& r) {
    Record filtered{};
    filtered[2]=r[2];
    filtered[3]=r[3];
    filtered[8]=r[8]&1;
    filtered[14]=r[14];
    std::memcpy(filtered.data()+16,r.data()+16,8);
    std::memcpy(filtered.data()+28,r.data()+28,12);
    r=filtered;
}
inline bool physical(const Record& r, unsigned index, const Geometry& g, const Links& links) {
    const auto* p = r.data();
    return (p[8] & 1) && g.record == index && g.vertices == field<uint16_t>(p+2) &&
        g.stride == p[14] && g.index_base == field<unsigned>(p+16) &&
        g.stream_offset == field<unsigned>(p+20) && g.first_index == field<unsigned>(p+28) &&
        g.indices == field<unsigned>(p+32) && g.vertices_before == field<unsigned>(p+36) &&
        g.vb_bytes == links.width && g.ib_bytes == uint64_t(links.indices)*2;
}

struct Sample {
    EquippedSlotSnapshot wear;
    Links links;
    std::vector<Record> records;
    bool operator==(const Sample& b) const {
        return wear == b.wear && links == b.links && records == b.records;
    }
};

template<class Read> Sample sample(Read read, Address base, const Character& actor, unsigned part) {
    Sample result{};
    auto& w = result.wear;
    w = read_equipped_slot(read, base, actor, 0, part);
    if (!w.player || !w.count || w.count > 4096) return {};
    read_links(read, base, w, result.links);
    result.records.resize(w.count);
    for (unsigned i=0; i<w.count; ++i) {
        if (!read(w.records + i*80, result.records[i])) return {};
        retain_metadata(result.records[i]);
    }
    return result;
}

// Equality of metadata cannot prove that the uploaded bytes or the owner match.
inline std::pair<unsigned, unsigned> compare(const Sample& s, const PackedGeometry& packed) {
    const auto path = model_path(s.wear);
    unsigned lod = 0, matches = 0;
    for (unsigned i=0; i<s.records.size(); ++i) {
        if (!(s.records[i][8] & 1)) continue;
        const auto it = packed.records.find({path, lod++});
        if (it != packed.records.end() && physical(s.records[i], i, it->second, s.links)) ++matches;
    }
    return {lod, matches};
}

// A local replacement may have no structural overlap with its stock namesake.
// Only read a validated relative equipment path. Never load it as code.
struct LocalIndex {
    PackedGeometry index;
    std::map<std::string,std::string> status;
    std::string load(const std::filesystem::path& native, const std::string& name) {
        auto [it, fresh] = status.try_emplace(name,"absent");
        auto& result = it->second;
        if (!fresh) return result;
        try {
            const auto slash=name.rfind('/');
            if (slash==std::string::npos || directory_slot(name.substr(0,slash)).empty() ||
                !equipment_model_name(name.substr(slash+1))) return result="unsupported_path";
            if (!std::filesystem::is_regular_file(native/name)) return result;
            const auto data=read_model(native,name);
            if (data.size()<96 || std::memcmp(data.data(),"MOD\0\xed\0",6)) return result="invalid";
            const auto table=field<uint64_t>(data.data()+72);
            const unsigned count=field<uint16_t>(data.data()+8);
            if (count>4096 || table>data.size() || 80ull*count>data.size()-table) return result="invalid";
            result="local";
            unsigned ordinal=0;
            for (unsigned i=0; i<count; ++i) {
                const auto* r=data.data()+table+i*80;
                if (!(r[8]&1)) continue;
                const auto lod=ordinal++;
                if (!field<uint16_t>(r+2) && !field<unsigned>(r+32)) continue;
                index.records.emplace(TargetId{name,lod},geometry_at(data,lod));
            }
        } catch (const std::exception&) {
            result="invalid";
            index.records.erase(index.records.lower_bound({name,0}),index.records.upper_bound({name,UINT_MAX}));
        }
        return result;
    }
};
}
