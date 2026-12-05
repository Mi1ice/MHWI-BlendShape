#pragma once
#include <string>
#include <string_view>

namespace mhwi::equipment {
inline char normalized_path_char(char c) noexcept {
    if (c == '\\') return '/';
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 'a' - 'A') : c;
}
inline std::string normalized_resource_path(std::string path) {
    for (char& c : path) c = normalized_path_char(c);
    return path;
}
inline std::string normalized_model_path(std::string path) {
    path = normalized_resource_path(std::move(path));
    if (path.size() < 5 || path.compare(path.size() - 5, 5, ".mod3")) path += ".mod3";
    return path;
}
}
