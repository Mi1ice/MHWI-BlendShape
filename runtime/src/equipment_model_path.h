#pragma once
#include <string>

namespace mhwi::equipment {
inline std::string normalized_resource_path(std::string path) {
    for (char& c : path) {
        if (c == '\\') c = '/';
        else if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    }
    return path;
}
inline std::string normalized_model_path(std::string path) {
    path = normalized_resource_path(std::move(path));
    if (path.size() < 5 || path.compare(path.size() - 5, 5, ".mod3")) path += ".mod3";
    return path;
}
}
