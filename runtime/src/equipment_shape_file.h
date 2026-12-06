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
            throw std::runtime_error("cannot verify packed record " + model + " LOD0/" + std::to_string(ordinal));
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

struct ShapeBlock {
    unsigned ordinal;
    size_t offset, length;
};

struct ShapeDirectory {
    author::Charge storage;
    std::vector<ShapeBlock> blocks;
    uint64_t fingerprint{};
    const ShapeBlock& target(unsigned ordinal) const {
        const auto it = std::lower_bound(blocks.begin(), blocks.end(), ordinal,
            [](const ShapeBlock& block, unsigned n) { return block.ordinal < n; });
        if (it == blocks.end() || it->ordinal != ordinal) throw std::runtime_error("missing V4 block");
        return *it;
    }
};

inline std::ifstream open_shape(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    input.exceptions(std::ios::badbit);
    return input;
}

inline std::string shape_model(const std::filesystem::path& file, const ModelSource& source) {
    auto name = file.filename();
    name.replace_extension(".mod3");
    auto model = resource_directory(file.parent_path(), source.native) + "/" + normalized_model_path(name.u8string());
    slot_for(model);
    return model;
}

inline ShapeDirectory read_directory_index(std::istream& input) {
    if (!input) throw std::runtime_error("cannot open shape file");
    input.seekg(0, std::ios::end);
    const std::streamoff size = input.tellg();
    if (size < 0) throw std::runtime_error("cannot determine shape size");
    input.seekg(0);
    constexpr std::string_view legacy = "MHWI_EQUIPMENT_V3";
    char magic[legacy.size()+1]{};
    input.read(magic, sizeof(magic));
    if (std::string_view(magic,legacy.size()) == legacy &&
        (input.gcount() == static_cast<std::streamsize>(legacy.size()) || std::isspace(static_cast<unsigned char>(magic[legacy.size()]))))
        throw std::runtime_error("legacy V3 skipped: re-export in Blender and remove this file manually");
    input.clear();
    input.seekg(0);
    author::checked(static_cast<uint64_t>(size), author::limits.container, "V4 container bytes");
    ShapeDirectory index;
    author::Charge scratch;
    scratch.add(4*author::limits.line + 1024, "V4 index workspace");
    ShapeInput reader{input};
    reader.byte_limit = author::limits.container;
    std::string line, tag, owner, count_text, extra;
    reader.line(line);
    std::istringstream header(line);
    if (!(header >> tag >> owner >> count_text) || header >> extra || tag != "MHWI_EQUIPMENT_V4" ||
        owner.size()!=32 || owner.find_first_not_of("0123456789abcdef")!=owner.npos)
        throw std::runtime_error("invalid V4 header");
    const size_t count = author::checked(number(count_text), UINT16_MAX, "V4 block count");
    if (count > static_cast<size_t>(size)/4) throw std::runtime_error("invalid V4 block count");
    index.storage.add(author::multiply(count, sizeof(ShapeBlock)), "V4 index");
    index.blocks.reserve(count);
    size_t total{};
    for (size_t i=0; i<count; ++i) {
        if (!reader.line(line)) throw std::runtime_error("truncated V4 directory");
        std::istringstream row(line);
        std::string ord, len;
        if (!(row >> ord >> len) || row >> extra) throw std::runtime_error("invalid V4 directory");
        const auto ordinal = number(ord), length = number(len);
        if (ordinal >= UINT16_MAX || (!index.blocks.empty() && ordinal <= index.blocks.back().ordinal) ||
            !length || length > static_cast<size_t>(size)-total)
            throw std::runtime_error("invalid V4 block range or ordinal");
        index.blocks.push_back({static_cast<unsigned>(ordinal), total, static_cast<size_t>(length)});
        total += static_cast<size_t>(length);
    }
    if (reader.bytes > static_cast<size_t>(size) || total != static_cast<size_t>(size)-reader.bytes)
        throw std::runtime_error("V4 directory length mismatch");
    for (auto& block : index.blocks) block.offset += reader.bytes;
    index.fingerprint = reader.fingerprint;
    return index;
}

inline Submesh read_block(std::istream& input, const ShapeBlock& block, const ModelSource& source,
                          const std::string& model, author::Charge* owner = nullptr, uint64_t* fingerprint = nullptr) {
    author::checked(block.length, author::limits.file, "V4 block bytes");
    input.clear();
    input.seekg(static_cast<std::streamoff>(block.offset));
    if (!input) throw std::runtime_error("cannot seek V4 block");
    author::Charge local_owner;
    auto& payload = owner ? *owner : local_owner;
    author::Charge scratch;
    // Bounded line/token streams, regex path temporaries and a single seen bitmap.
    scratch.add(16*author::limits.line + 8192 + 4096 +
                author::multiply(model.size()+1, 32), "parser workspace");
    // Submesh, slot and two digest strings. File/registry storage has a separate lifetime.
    payload.add(sizeof(Submesh) + 384, "target metadata");
    ShapeInput reader{input};
    std::string line;
    reader.boundary = block.length;
    reader.line(line);
    std::istringstream row(line);
    row.exceptions(std::ios::badbit);
    std::vector<std::string> h;
    std::string token;
    while (h.size() <= 16 && row >> token) h.push_back(std::move(token));
    if (h.size() != 15 || h[0] != "0" || number(h[1]) != block.ordinal)
        throw std::runtime_error("invalid V4 block header or ordinal");
    Submesh target{slot_for(model), model, block.ordinal, {}, {}};
    const std::string where = model + " LOD0/" + std::to_string(block.ordinal);
    const auto declared = declared_geometry(h.begin());
    target.geometry = source.geometry(model, block.ordinal);
    if (const auto* difference = geometry_difference(declared, target.geometry))
        throw std::runtime_error(std::string("base_mismatch: ") + difference);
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
    if (input.bad() || reader.bytes != block.length) throw std::runtime_error("cannot read V4 block");
    if (fingerprint) *fingerprint = reader.fingerprint;
    return target;
}

using Catalogue = std::map<TargetId, Submesh>;

inline const Submesh& load(Catalogue& catalogue, const std::filesystem::path& file,
                           const std::filesystem::path& root, unsigned ordinal = UINT_MAX) {
    auto input = open_shape(file);
    auto index = read_directory_index(input);
    if (ordinal == UINT_MAX && index.blocks.size() != 1) throw std::runtime_error("select a V4 block");
    const auto& block = ordinal == UINT_MAX ? index.blocks.front() : index.target(ordinal);
    const auto model = shape_model(file, {root});
    auto target = read_block(input, block, {root}, model);
    auto [entry, inserted] = catalogue.try_emplace(TargetId{model,block.ordinal}, std::move(target));
    if (!inserted) throw std::runtime_error("duplicate target: " + model);
    return entry->second;
}
} // namespace mhwi::equipment
