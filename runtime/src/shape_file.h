#pragma once

#include <cstdint>

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <istream>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace mhwi {

// A MOD3 mesh record stores its vertex count in 16 bits.
inline constexpr std::size_t max_equipment_vertices = UINT16_MAX;

struct ShapeKeyData {
    std::string name;
    std::array<float, 3> offset{};
    std::vector<std::array<float, 3>> by_vertex;

    const std::array<float, 3>& offset_at(std::size_t vertex) const {
        return by_vertex.empty() ? offset : by_vertex[vertex];
    }
};

inline bool read_delta(std::istream& input, std::array<float, 3>& delta) {
    for (auto& component : delta) {
        if (!(input >> component) || !std::isfinite(component)) return false;
        const auto next = input.peek();
        if (next != std::char_traits<char>::eof() && !std::isspace(static_cast<unsigned char>(next)))
            return false;
    }
    std::string extra;
    return !(input >> extra);
}

inline std::optional<ShapeKeyData> read_shape_record(std::istream& input,
                                                      std::size_t vertex_count,
                                                      std::string* diagnostic = nullptr) {
    std::string line, extra;
    if (!std::getline(input, line)) return std::nullopt;
    std::istringstream row(line);
    row.imbue(std::locale::classic());
    ShapeKeyData shape;
    std::string scope;
    const auto first = (row >> std::ws).peek();
    if (first != '"' || !(row >> std::quoted(shape.name) >> scope) || shape.name.empty())
        return std::nullopt;
    for (const unsigned char ch : shape.name)
        if (ch < 32 || ch == 127) return std::nullopt;
    if (scope == "all") {
        if (!read_delta(row, shape.offset)) return std::nullopt;
        if (!std::getline(input, line) || line != "end") return std::nullopt;
        return shape;
    }
    if (scope != "indexed" || row >> extra) return std::nullopt;
    if (vertex_count > max_equipment_vertices) return std::nullopt;
    shape.by_vertex.resize(vertex_count);
    std::vector<bool> seen(vertex_count);
    bool any = false;
    std::string index_token;
    while (std::getline(input, line)) {
        if (line == "end")
            return any ? std::optional{std::move(shape)} : std::nullopt;
        std::istringstream record(line);
        record.imbue(std::locale::classic());
        record >> std::ws;
        if (record.eof()) continue;
        if (!(record >> index_token)) return std::nullopt;
        std::size_t index;
        const auto end = index_token.data() + index_token.size();
        const auto parsed = std::from_chars(index_token.data(), end, index);
        if (parsed.ec == std::errc{} && parsed.ptr == end && index >= vertex_count && diagnostic)
            *diagnostic = shape.name + ": vertex " + index_token + " outside [0," + std::to_string(vertex_count) + ")";
        if (parsed.ec != std::errc{} || parsed.ptr != end || index >= vertex_count || seen[index] ||
            !read_delta(record, shape.by_vertex[index])) return std::nullopt;
        seen[index] = true;
        any = true;
    }
    return std::nullopt;
}

} // namespace mhwi
