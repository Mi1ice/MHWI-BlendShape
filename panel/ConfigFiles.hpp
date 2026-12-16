#pragma once
#include "EquipmentClient.hpp"
#include "../facial_expression/mapping/Mapping.hpp"
#include <filesystem>
#include <map>
#include <optional>

namespace panel::config {
namespace fs = std::filesystem;
using Rule = facial_expression::mapping::Rule;
using Key = std::pair<uint32_t, std::string>;
struct Equipment {
    std::map<Key, float> manual;
    std::map<Key, Rule> bindings;
    bool hideFaceHair{};
    bool operator==(const Equipment&) const = default;
};

struct File {
    uint32_t part;
    std::string model;
    auto operator<=>(const File&) const = default;
};
inline const File preferences{MHWI_EQUIPMENT_SLOTS, {}};
inline constexpr size_t maxBytes = 1024 * 1024, maxEntries = 8192;
enum class Error { None, Path, Io, Invalid, Limit, Conflict, Capacity, Stale, Rejected, Unavailable };
const char* message(Error error);

// nullopt is proven absence. Empty or unreadable files never mean defaults.
using Bytes = std::optional<std::string>;
struct Document {
    Equipment equipment;
    bool automatic{};
    Bytes original;
};
Error decode(const File& file, Bytes bytes, Document& result);
Error encode(const File& file, const Document& value, std::string& bytes);

struct Files {
    fs::path game;
    decltype(&MoveFileExW) publish{MoveFileExW};
    Error load(const File& file, Document& result) const;
    Error save(const File& file, const Bytes& original, const std::string& bytes) const;
};
}
