#pragma once

#include "shape_file.h"
#include "equipment_model_path.h"
#include <windows.h>
#include <bcrypt.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>
#include <string_view>
#include <memory>

namespace mhwi::equipment {

struct Geometry {
    unsigned record, stride, vertices, indices, first_index, index_base, stream_offset, vertices_before;
    uint64_t vertex_data_offset_bytes, vb_bytes, ib_bytes;
    std::string positions, topology;
};

struct Submesh {
    std::string slot, model;
    unsigned lod0;
    Geometry geometry;
    std::vector<ShapeKeyData> keys;
};

inline std::string directory_slot(const std::string& directory) {
    static const std::regex path("pl/[fm]_equip/[a-z0-9_-]+/(helm|body|arm|wst|leg)/mod");
    static const std::map<std::string, std::string> slots{
        {"helm","head"}, {"body","body"}, {"arm","arms"}, {"wst","waist"}, {"leg","legs"}};
    std::smatch match;
    if (!std::regex_match(directory, match, path)) return {};
    return slots.at(match[1].str());
}

inline bool equipment_model_name(const std::string& name) {
    static const std::regex filename("[a-z0-9_-]+\\.mod3");
    return std::regex_match(name, filename);
}

inline std::string slot_for(const std::string& model) {
    const auto slash = model.rfind('/');
    const auto slot = directory_slot(model.substr(0, slash));
    if (slot.empty() || model.size() > 260 || !equipment_model_name(model.substr(slash+1)))
        throw std::runtime_error("invalid equipment path: " + model);
    return slot;
}

inline std::string sha256(const unsigned char* bytes, size_t size) {
    unsigned char digest[32];
    if (size > ULONG_MAX || BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
        const_cast<unsigned char*>(bytes), static_cast<ULONG>(size), digest, sizeof(digest)) < 0)
        throw std::runtime_error("cannot hash MOD3 data");
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (auto b : digest) {
        result += hex[b >> 4];
        result += hex[b & 15];
    }
    return result;
}

template<class T> inline T field(const unsigned char* p) {
    T value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}

inline Geometry geometry_at(const std::vector<unsigned char>& data, unsigned lod0) {
    const auto* h = data.data();
    if (data.size() < 96 || std::memcmp(h, "MOD\0\xed\0", 6))
        throw std::runtime_error("invalid MOD3 v237 header");
    const auto count = field<uint16_t>(h+8);
    const auto table = field<uint64_t>(h+72), vb = field<uint64_t>(h+80), ib = field<uint64_t>(h+88);
    const auto vb_bytes = field<uint64_t>(h+24), ib_bytes = uint64_t(field<uint32_t>(h+16))*2;
    if (table < 96 || table > vb || vb > ib || ib > data.size() || count*80u > vb-table ||
        vb_bytes > ib-vb || ib_bytes > data.size()-ib)
        throw std::runtime_error("invalid MOD3 buffer ranges");
    unsigned ordinal = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto* r = h+table+i*80;
        if (!(r[8] & 1) || ordinal++ != lod0) continue;
        Geometry g{};
        g.record = i;
        g.stride = r[14];
        g.vertices = field<uint16_t>(r+2);
        g.indices = field<uint32_t>(r+32);
        g.first_index = field<uint32_t>(r+28);
        g.index_base = field<uint32_t>(r+16);
        g.stream_offset = field<uint32_t>(r+20);
        g.vertices_before = field<uint32_t>(r+36);
        g.vertex_data_offset_bytes = g.stream_offset + g.stride*(uint64_t(g.index_base) + g.vertices_before);
        g.vb_bytes = vb_bytes;
        g.ib_bytes = ib_bytes;
        if (!g.vertices || g.stride < 12 || g.vertex_data_offset_bytes > vb_bytes ||
            g.vertices*g.stride > vb_bytes-g.vertex_data_offset_bytes || !g.indices || g.indices%3 ||
            uint64_t(g.first_index)+g.indices > ib_bytes/2)
            throw std::runtime_error("invalid MOD3 submesh ranges");
        author::Charge position_charge;
        position_charge.add(author::multiply(g.vertices, 12), "position hashing");
        author::checkpoint("positions");
        std::vector<unsigned char> positions(g.vertices*12);
        for (unsigned v = 0; v < g.vertices; ++v)
            std::memcpy(positions.data()+12*v, h+vb+g.vertex_data_offset_bytes+v*g.stride, 12);
        const auto* indices = h+ib+uint64_t(g.first_index)*2;
        for (unsigned j = 0; j < g.indices; ++j) {
            const auto index = field<uint16_t>(indices+size_t(j)*2);
            if (index < g.index_base || index-g.index_base >= g.vertices)
                throw std::runtime_error("invalid MOD3 triangle index");
        }
        g.positions = sha256(positions.data(), positions.size());
        g.topology = sha256(indices, size_t(g.indices)*2);
        return g;
    }
    throw std::runtime_error("base_mismatch: LOD 0 submesh " + std::to_string(lod0) + " absent");
}

inline std::vector<unsigned char> read_model(const std::filesystem::path& root, const std::string& model,
                                             author::Charge* scratch = nullptr) {
    std::ifstream file(root / model, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size < 0) throw std::runtime_error("cannot open " + (root/model).u8string());
    const auto count = author::checked(static_cast<uint64_t>(size), author::limits.model, "MOD3 bytes");
    if (scratch) scratch->add(count, "MOD3 buffer");
    author::checkpoint("model");
    std::vector<unsigned char> bytes(count);
    if (!file.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size))
        throw std::runtime_error("cannot read " + model);
    if (file.peek() != std::char_traits<char>::eof() || file.bad())
        throw std::runtime_error("cannot verify changed MOD3: " + model);
    return bytes;
}

inline uint64_t number(const std::string& text) {
    uint64_t result{};
    const auto* end = text.data()+text.size();
    const auto parsed = std::from_chars(text.data(), end, result);
    if (parsed.ec != std::errc{} || parsed.ptr != end) throw std::runtime_error("invalid integer: " + text);
    return result;
}

// Generated from the unmodified game's MOD3 records, independently of shape files.
using TargetId = std::pair<std::string, unsigned>;
struct PackedGeometry {
    std::map<TargetId, Geometry> records;
    std::map<std::string, std::string> digests;
    void read(std::istream& input) {
        std::string model, digest;
        unsigned count;
        auto valid_digest = [](const std::string& value) {
            return value.size()==64 && value.find_first_not_of("0123456789abcdef")==std::string::npos;
        };
        while (input >> model) {
            if (!(input >> digest >> count) || !valid_digest(digest) || count>UINT16_MAX ||
                !digests.emplace(model,digest).second)
                throw std::runtime_error("invalid packed index header");
            for (unsigned i = 0; i < count; ++i) {
                Geometry g{};
                unsigned ordinal;
                if (!(input >> ordinal >> g.record >> g.stride >> g.vertices >> g.indices >> g.first_index
                      >> g.index_base >> g.stream_offset >> g.vertices_before >> g.vertex_data_offset_bytes
                      >> g.vb_bytes >> g.ib_bytes >> g.positions >> g.topology))
                    throw std::runtime_error("invalid packed geometry: " + model);
                if (ordinal>=UINT16_MAX || !g.vertices || g.vertices>UINT16_MAX || g.stride<12 ||
                    g.stride>UINT8_MAX || !g.indices || g.indices%3 ||
                    g.vertex_data_offset_bytes!=g.stream_offset+uint64_t(g.stride)*(uint64_t(g.index_base)+g.vertices_before) ||
                    g.vertex_data_offset_bytes>g.vb_bytes || uint64_t(g.stride)*g.vertices>g.vb_bytes-g.vertex_data_offset_bytes ||
                    uint64_t(g.first_index)+g.indices>g.ib_bytes/2 || !valid_digest(g.positions) || !valid_digest(g.topology) ||
                    !records.emplace(TargetId{model,ordinal},std::move(g)).second)
                    throw std::runtime_error("invalid packed index record");
            }
        }
    }
};

struct ModelSource {
    const std::filesystem::path& native;
    const PackedGeometry* packed{};
    const std::filesystem::path* extracted{};
    const std::filesystem::path* file_root(const std::string& model) const {
        if (!packed || std::filesystem::exists(std::filesystem::symlink_status(native / model))) return &native;
        if (extracted && !extracted->empty() && std::filesystem::exists(*extracted / model)) return extracted;
        return nullptr;
    }
    Geometry geometry(const std::string& model, unsigned ordinal) const {
        if (const auto* root = file_root(model)) {
            author::Charge scratch;
            return geometry_at(read_model(*root, model, &scratch), ordinal);
        }
        if (!packed->digests.count(model)) throw std::runtime_error("cannot verify packed model: " + model);
        auto it = packed->records.find({model, ordinal});
        if (it == packed->records.end())
            throw std::runtime_error("base_mismatch: missing packed record " + model + " LOD0/" + std::to_string(ordinal));
        return it->second;
    }
};

inline bool load_stock_sources(HMODULE module, PackedGeometry& packed, std::filesystem::path& extracted) {
    wchar_t buffer[32768];
    const auto length = GetEnvironmentVariableW(L"MHWI_PACKED_MODEL_ROOT", buffer, ARRAYSIZE(buffer));
    if (length && length < ARRAYSIZE(buffer)) extracted = buffer;
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(105), MAKEINTRESOURCEW(10));
    if (!resource) return false;
    const auto size = SizeofResource(module,resource);
    const auto* data = static_cast<const char*>(LockResource(LoadResource(module,resource)));
    if (!data || !size) return false;
    std::istringstream input(std::string(data,size));
    input.exceptions(std::ios::badbit);
    PackedGeometry parsed;
    parsed.read(input);
    if (!input.eof() || parsed.records.empty()) return false;
    packed = std::move(parsed);
    return true;
}

inline std::string resource_directory(const std::filesystem::path& directory, const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    auto absolute = [](const fs::path& p) {
        return fs::u8path(normalized_resource_path(fs::absolute(p).lexically_normal().generic_u8string()));
    };
    return absolute(directory).lexically_relative(absolute(root)).generic_u8string();
}

inline std::set<std::string> model_candidates(const ModelSource& source, const std::string& directory,
                                              author::Charge& scratch) {
    namespace fs = std::filesystem;
    const std::string prefix = directory + "/";
    std::set<std::string> models;
    auto add = [&](const std::string& candidate) {
        if (models.count(candidate)) return;
        // Covers the candidate node, match/failure lists and transient copies.
        scratch.add(512 + author::multiply(candidate.size()+1, 12), "model candidates");
        models.insert(candidate);
    };
    if (source.packed) {
        const auto& stock = source.packed->digests;
        for (auto it = stock.lower_bound(prefix); it != stock.end() && it->first.compare(0, prefix.size(), prefix) == 0; ++it)
            add(it->first);
    }
    for (const auto* root : {&source.native, source.extracted}) {
        if (!root || root->empty() || !fs::exists(*root / directory)) continue;
        for (const auto& entry : fs::directory_iterator(*root / directory)) {
            if (_wcsicmp(entry.path().extension().c_str(), L".mod3")) continue;
            const auto name = normalized_model_path(entry.path().filename().u8string());
            if (equipment_model_name(name)) add(prefix + name);
        }
    }
    return models;
}

inline Geometry declared_geometry(std::vector<std::string>::const_iterator fields) {
    auto integer = [&](unsigned i) {
        const auto n = number(fields[i]);
        if (n > UINT_MAX) throw std::runtime_error("invalid geometry integer");
        return static_cast<unsigned>(n);
    };
    Geometry g{};
    g.record = integer(2);
    g.stream_offset = integer(3);
    g.vertices_before = integer(4);
    g.index_base = integer(5);
    g.first_index = integer(6);
    g.vertices = integer(7);
    g.indices = integer(8);
    g.vb_bytes = number(fields[9]);
    g.ib_bytes = number(fields[10]);
    g.stride = integer(11);
    g.positions = fields[12];
    g.topology = fields[13];
    for (const auto* hash : {&g.positions, &g.topology})
        if (hash->size() != 64 || hash->find_first_not_of("0123456789abcdef") != std::string::npos)
            throw std::runtime_error("invalid fingerprint");
    return g;
}

inline const char* geometry_difference(const Geometry& a, const Geometry& b) {
    if (a.record != b.record || a.stream_offset != b.stream_offset || a.vertices_before != b.vertices_before ||
        a.index_base != b.index_base || a.first_index != b.first_index) return "record or range";
    if (a.vertices != b.vertices || a.indices != b.indices || a.vb_bytes != b.vb_bytes ||
        a.ib_bytes != b.ib_bytes || a.stride != b.stride) return "geometry dimensions";
    if (a.positions != b.positions) return "ordered positions";
    if (a.topology != b.topology) return "topology";
    return nullptr;
}

inline bool same_geometry(const Geometry& a, const Geometry& b) {
    return geometry_difference(a, b) == nullptr;
}

struct MatchClaims {
    author::Charge workspace;
    std::vector<TargetId> targets, unreadable;
};
struct UnmatchedModels : std::runtime_error {
    std::shared_ptr<MatchClaims> claims;
    explicit UnmatchedModels(const std::string& reason) : std::runtime_error(reason), claims(std::make_shared<MatchClaims>()) {}
};

struct AmbiguousModels : std::runtime_error {
    std::shared_ptr<MatchClaims> claims;
    AmbiguousModels(std::vector<TargetId> matches, author::Charge& scratch)
        : std::runtime_error("ambiguous models"), claims(std::make_shared<MatchClaims>()) {
        claims->workspace.swap(scratch);
        claims->targets = std::move(matches);
    }
};

// A reload has exactly one registered model and needs no allocating claim/error list.
struct RegisteredModelFailure : std::exception {
    bool mismatch;
    const char* description;
    RegisteredModelFailure(bool differs, const char* detail) noexcept : mismatch(differs), description(detail) {}
    const char* what() const noexcept override { return description; }
};

inline Geometry match_installed_model(const ModelSource& source, const std::set<std::string>& models,
                                      const Geometry& declared, TargetId& id, std::vector<TargetId>& matches,
                                      author::Charge& scratch, bool registered) {
    Geometry matched{};
    std::vector<TargetId> unavailable, mismatch;
    std::string details;
    for (const auto& model : models) {
        try {
            if (!source.file_root(model) && source.packed && !source.packed->records.count({model, id.second}))
                throw std::runtime_error("cannot verify packed record");
            const auto actual = source.geometry(model, id.second);
            if (const auto* diff = geometry_difference(declared, actual)) {
                if (registered) throw RegisteredModelFailure(true,diff);
                mismatch.emplace_back(model, id.second);
                if (details.size() < 512) details += model + " (" + diff + ") ";
            } else {
                matches.emplace_back(model, id.second);
                matched = actual;
            }
        } catch (const std::runtime_error& e) {
            const std::string_view reason = e.what();
            const bool differs = reason.rfind("base_mismatch:",0)==0;
            if (registered) throw RegisteredModelFailure(differs, differs ? "registered geometry mismatch" : "registered geometry unavailable");
            auto& failures = differs ? mismatch : unavailable;
            failures.emplace_back(model, id.second);
            if (details.size() < 512) details.append(model).append(" (").append(reason).append(") ");
        }
    }
    if (matches.empty()) {
        if (models.empty()) throw std::runtime_error("cannot verify geometry: " + id.first);
        UnmatchedModels error((unavailable.empty() ? "base_mismatch: " : "cannot verify geometry: ") + details);
        error.claims->workspace.swap(scratch);
        error.claims->targets = std::move(mismatch);
        error.claims->unreadable = std::move(unavailable);
        throw error;
    }
    if (matches.size() == 1) id = matches.front();
    return matched;
}

inline int shape_length_slot() {
    static const int slot = std::ios_base::xalloc();
    return slot;
}

inline Submesh read_submesh(std::istream& input, const std::filesystem::path& file,
                            const ModelSource& source, TargetId& id,
                            const std::string& registered_model = {}, author::Charge* owner = nullptr,
                            uint64_t* fingerprint = nullptr) {
    author::Charge local_owner;
    auto& payload = owner ? *owner : local_owner;
    author::Charge scratch;
    // Bounded line/token streams, regex path temporaries and a single seen bitmap.
    scratch.add(16*author::limits.line + 8192 + 4096 +
                author::multiply(file.native().size()+1, 32), "parser workspace");
    // Submesh, slot and two digest strings. File/registry storage has a separate lifetime.
    payload.add(sizeof(Submesh) + 384, "target metadata");
    ShapeInput reader{input};
    std::string line;
    reader.line(line);
    std::istringstream row(line);
    row.exceptions(std::ios::badbit);
    std::vector<std::string> h;
    std::string token;
    while (h.size() <= 16 && row >> token) h.push_back(std::move(token));
    if (h.size() < 3 || h.front() != "MHWI_EQUIPMENT_V3") throw std::runtime_error("invalid shape header");
    const auto ordinal = number(h[2]);
    if (ordinal < UINT16_MAX) id.second = static_cast<unsigned>(ordinal);
    const auto directory = resource_directory(std::filesystem::absolute(file).parent_path(), source.native);
    const auto slot = directory_slot(directory);
    if (slot.empty()) throw std::runtime_error("invalid equipment directory: " + directory);
    const auto candidates = registered_model.empty() ? model_candidates(source, directory, scratch)
                                                      : std::set<std::string>{registered_model};
    std::string model;
    if (candidates.size() == 1) model = *candidates.begin();
    else if (candidates.empty()) model = directory + "/";
    const auto fields = h.begin() + 1;
    if (ordinal < UINT16_MAX) id = {model, static_cast<unsigned>(ordinal)};
    if (h.size() != 16) throw std::runtime_error("invalid shape header");
    if (fields[0] != "0" || ordinal >= UINT16_MAX)
        throw std::runtime_error("invalid target: " + model);
    Submesh target{slot, model, static_cast<unsigned>(ordinal), {}, {}};
    const std::string where = model + " LOD0/" + std::to_string(ordinal);
    const auto declared = declared_geometry(fields);
    std::vector<TargetId> matches;
    target.geometry = match_installed_model(source, candidates, declared, id, matches, scratch, !registered_model.empty());
    target.model = id.first;
    payload.add(target.model.capacity()+1, "target model path");
    const auto keys = number(h.back());
    if (!keys) throw std::runtime_error("missing keys at " + where);
    author::checked(keys, author::limits.keys, "key count");
    payload.add(author::multiply(static_cast<size_t>(keys), sizeof(ShapeKeyData)+sizeof(float)), "key arrays");
    scratch.add(author::multiply(static_cast<size_t>(keys), 96), "key name index");
    target.keys.reserve(static_cast<size_t>(keys));
    std::set<std::string_view> names;
    for (uint64_t i = 0; i < keys; ++i) {
        std::string error = "invalid key " + std::to_string(i);
        auto key = read_shape_record(reader, declared.vertices, &error, &payload);
        if (!key) throw std::runtime_error(where + ": " + error);
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, key->name.c_str(), -1, nullptr, 0))
            throw std::runtime_error(where + ": invalid UTF-8 key name");
        target.keys.push_back(std::move(*key));
        const auto& name = target.keys.back().name;
        if (!names.insert(name).second) throw std::runtime_error(where + ": duplicate key " + name);
    }
    std::string extra;
    while (reader.line(extra))
        if (extra.find_first_not_of(" \t\r\v\f") != std::string::npos)
            throw std::runtime_error("unexpected trailing data");
    const auto declared_bytes = input.iword(shape_length_slot());
    if (input.bad() || (declared_bytes && reader.bytes != static_cast<size_t>(declared_bytes-1)))
        throw std::runtime_error("cannot read shape file");
    if (matches.size() > 1) throw AmbiguousModels(std::move(matches), scratch);
    if (fingerprint) *fingerprint = reader.fingerprint;
    return target;
}

using Catalogue = std::map<TargetId, Submesh>;

inline std::ifstream open_shape(const std::filesystem::path& file, unsigned* rejected_ordinal = nullptr) {
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    if (input) {
        const auto size = input.tellg();
        if (size < 0) throw std::runtime_error("cannot size shape file");
        if (rejected_ordinal && static_cast<uint64_t>(size) > author::limits.file) {
            // Attribute an oversized file without consuming its body or allocating a token list.
            char prefix[16385]{};
            input.seekg(0).getline(prefix, sizeof(prefix));
            std::string_view header(prefix);
            auto token = [&]() {
                const auto start = header.find_first_not_of(" \t\r\v\f");
                if (start == header.npos) return std::string_view{};
                header.remove_prefix(start);
                auto word = header.substr(0,header.find_first_of(" \t\r\v\f"));
                header.remove_prefix(word.size());
                return word;
            };
            if (token() == "MHWI_EQUIPMENT_V3" && token() == "0") {
                const auto word = token();
                unsigned ordinal{};
                if (!word.empty() && (!header.empty() || !input.fail())) {
                    const auto end = word.data()+word.size();
                    const auto parsed = std::from_chars(word.data(),end,ordinal);
                    if (parsed.ec == std::errc{} && parsed.ptr == end && ordinal < UINT16_MAX)
                        *rejected_ordinal = ordinal;
                }
            }
        }
        const auto bytes = author::checked(static_cast<uint64_t>(size), author::limits.file, "V3 bytes");
        input.exceptions(std::ios::badbit);
        input.iword(shape_length_slot()) = static_cast<long>(bytes+1);
        input.seekg(0);
    }
    return input;
}

inline const Submesh& load(Catalogue& catalogue, const std::filesystem::path& file, const std::filesystem::path& root) {
    auto input = open_shape(file);
    if (!input) throw std::runtime_error("cannot open " + file.u8string());
    TargetId id;
    auto target = read_submesh(input, file, {root}, id);
    auto [entry, inserted] = catalogue.try_emplace(id, std::move(target));
    if (!inserted)
        throw std::runtime_error("duplicate target: " + id.first + " LOD0/" + std::to_string(id.second));
    return entry->second;
}
} // namespace mhwi::equipment
