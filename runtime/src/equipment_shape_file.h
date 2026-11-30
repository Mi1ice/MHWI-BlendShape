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

inline std::vector<unsigned char> read_model(const std::filesystem::path& root, const std::string& model) {
    std::ifstream file(root / model, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size < 0) throw std::runtime_error("cannot open " + (root/model).u8string());
    std::vector<unsigned char> bytes(static_cast<size_t>(size));
    if (!file.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size))
        throw std::runtime_error("cannot read " + model);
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
        while (input >> model >> digest >> count) {
            digests.emplace(model, digest);
            for (unsigned i = 0; i < count; ++i) {
                Geometry g{};
                unsigned ordinal;
                if (!(input >> ordinal >> g.record >> g.stride >> g.vertices >> g.indices >> g.first_index
                      >> g.index_base >> g.stream_offset >> g.vertices_before >> g.vertex_data_offset_bytes
                      >> g.vb_bytes >> g.ib_bytes >> g.positions >> g.topology))
                    throw std::runtime_error("invalid packed geometry: " + model);
                records.emplace(TargetId{model, ordinal}, std::move(g));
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
        if (const auto* root = file_root(model)) return geometry_at(read_model(*root, model), ordinal);
        if (!packed->digests.count(model)) throw std::runtime_error("cannot verify packed model: " + model);
        auto it = packed->records.find({model, ordinal});
        if (it == packed->records.end())
            throw std::runtime_error("base_mismatch: missing packed record " + model + " LOD0/" + std::to_string(ordinal));
        return it->second;
    }
};

inline void load_stock_sources(HMODULE module, PackedGeometry& packed, std::filesystem::path& extracted) {
    wchar_t buffer[32768];
    const auto length = GetEnvironmentVariableW(L"MHWI_PACKED_MODEL_ROOT", buffer, ARRAYSIZE(buffer));
    if (length && length < ARRAYSIZE(buffer)) extracted = buffer;
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(105), MAKEINTRESOURCEW(10));
    if (resource) {
        const auto* data = static_cast<const char*>(LockResource(LoadResource(module, resource)));
        if (data) {
            std::istringstream input(std::string(data, SizeofResource(module, resource)));
            packed.read(input);
        }
    }
}

inline std::string resource_directory(const std::filesystem::path& directory, const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    auto absolute = [](const fs::path& p) {
        return fs::u8path(normalized_resource_path(fs::absolute(p).lexically_normal().generic_u8string()));
    };
    return absolute(directory).lexically_relative(absolute(root)).generic_u8string();
}

inline std::set<std::string> model_candidates(const ModelSource& source, const std::string& directory) {
    namespace fs = std::filesystem;
    const std::string prefix = directory + "/";
    std::set<std::string> models;
    if (source.packed) {
        const auto& stock = source.packed->digests;
        for (auto it = stock.lower_bound(prefix); it != stock.end() && it->first.compare(0, prefix.size(), prefix) == 0; ++it)
            models.insert(it->first);
    }
    for (const auto* root : {&source.native, source.extracted}) {
        if (!root || root->empty() || !fs::exists(*root / directory)) continue;
        for (const auto& entry : fs::directory_iterator(*root / directory)) {
            if (_wcsicmp(entry.path().extension().c_str(), L".mod3")) continue;
            const auto name = normalized_model_path(entry.path().filename().u8string());
            if (equipment_model_name(name)) models.insert(prefix + name);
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

struct UnmatchedModels : std::runtime_error {
    std::vector<TargetId> mismatches, unreadable;
    explicit UnmatchedModels(const std::string& reason) : std::runtime_error(reason) {}
};

struct AmbiguousModels : std::runtime_error {
    std::vector<TargetId> targets;
    explicit AmbiguousModels(std::vector<TargetId> matches)
        : std::runtime_error("ambiguous models"), targets(std::move(matches)) {}
};

inline Geometry match_installed_model(const ModelSource& source, const std::set<std::string>& models,
                                      const Geometry& declared, TargetId& id, std::vector<TargetId>& matches) {
    Geometry matched{};
    std::vector<TargetId> unavailable, mismatch;
    std::string details;
    for (const auto& model : models) {
        try {
            if (!source.file_root(model) && source.packed && !source.packed->records.count({model, id.second}))
                throw std::runtime_error("cannot verify packed record");
            const auto actual = source.geometry(model, id.second);
            if (const auto* diff = geometry_difference(declared, actual)) {
                mismatch.emplace_back(model, id.second);
                details += model + " (" + diff + ") ";
            } else {
                matches.emplace_back(model, id.second);
                matched = actual;
            }
        } catch (const std::runtime_error& e) {
            const std::string reason = e.what();
            auto& failures = reason.rfind("base_mismatch:", 0) == 0 ? mismatch : unavailable;
            failures.emplace_back(model, id.second);
            details += model + " (" + reason + ") ";
        }
    }
    if (matches.empty()) {
        if (models.empty()) throw std::runtime_error("cannot verify geometry: " + id.first);
        UnmatchedModels error((unavailable.empty() ? "base_mismatch: " : "cannot verify geometry: ") + details);
        error.mismatches = std::move(mismatch);
        error.unreadable = std::move(unavailable);
        throw error;
    }
    if (matches.size() == 1) id = matches.front();
    return matched;
}

inline Submesh read_submesh(std::istream& input, const std::filesystem::path& file,
                            const ModelSource& source, TargetId& id,
                            const std::string& registered_model = {}) {
    std::string line;
    std::getline(input, line);
    std::istringstream row(line);
    const std::vector<std::string> h{std::istream_iterator<std::string>{row}, {}};
    if (h.size() < 3 || h.front() != "MHWI_EQUIPMENT_V3") throw std::runtime_error("invalid shape header");
    const auto directory = resource_directory(std::filesystem::absolute(file).parent_path(), source.native);
    const auto slot = directory_slot(directory);
    if (slot.empty()) throw std::runtime_error("invalid equipment directory: " + directory);
    const auto candidates = registered_model.empty() ? model_candidates(source, directory)
                                                      : std::set<std::string>{registered_model};
    std::string model;
    if (candidates.size() == 1) model = *candidates.begin();
    else if (candidates.empty()) model = directory + "/";
    const auto fields = h.begin() + 1;
    const auto ordinal = number(fields[1]);
    if (ordinal < UINT16_MAX) id = {model, static_cast<unsigned>(ordinal)};
    if (h.size() != 16) throw std::runtime_error("invalid shape header");
    if (fields[0] != "0" || ordinal >= UINT16_MAX)
        throw std::runtime_error("invalid target: " + model);
    Submesh target{slot, model, static_cast<unsigned>(ordinal), {}, {}};
    const std::string where = model + " LOD0/" + std::to_string(ordinal);
    const auto declared = declared_geometry(fields);
    std::vector<TargetId> matches;
    target.geometry = match_installed_model(source, candidates, declared, id, matches);
    target.model = id.first;
    const auto keys = number(h.back());
    if (!keys) throw std::runtime_error("missing keys at " + where);
    std::set<std::string> names;
    for (uint64_t i = 0; i < keys; ++i) {
        std::string error = "invalid key " + std::to_string(i);
        auto key = read_shape_record(input, declared.vertices, &error);
        if (!key) throw std::runtime_error(where + ": " + error);
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, key->name.c_str(), -1, nullptr, 0))
            throw std::runtime_error(where + ": invalid UTF-8 key name");
        if (!names.insert(key->name).second) throw std::runtime_error(where + ": duplicate key " + key->name);
        target.keys.push_back(std::move(*key));
    }
    std::string extra;
    if (input >> extra || input.bad() || !input.eof()) throw std::runtime_error("unexpected trailing data");
    if (matches.size() > 1) throw AmbiguousModels(std::move(matches));
    return target;
}

using Catalogue = std::map<TargetId, Submesh>;

inline const Submesh& load(Catalogue& catalogue, const std::filesystem::path& file, const std::filesystem::path& root) {
    std::ifstream input(file);
    if (!input) throw std::runtime_error("cannot open " + file.u8string());
    TargetId id;
    auto target = read_submesh(input, file, {root}, id);
    auto [entry, inserted] = catalogue.try_emplace(id, std::move(target));
    if (!inserted)
        throw std::runtime_error("duplicate target: " + id.first + " LOD0/" + std::to_string(id.second));
    return entry->second;
}
} // namespace mhwi::equipment
