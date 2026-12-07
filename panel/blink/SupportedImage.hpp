#pragma once
#include "Memory.hpp"
#include <filesystem>
#include <fstream>

namespace blink {
inline bool SupportedImage(uintptr_t image) {
    wchar_t path[32768]{}; const auto length=GetModuleFileNameW(nullptr,path,32768);
    if (!length || length>=32768) return false;
    std::ifstream file(std::filesystem::path(path),std::ios::binary|std::ios::ate);
    if (!file || file.tellg()!=84225952) return false;
    std::vector<char> bytes(84225952); file.seekg(0); file.read(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    if (!file || blink::Hash(bytes.data(),bytes.size())!="c2ebbbd2c49f216d484e31a5219bed419eb1e5e7d206d02cba040a3ab79d90ea") return false;
    std::array<unsigned char,89> selector{};
    return blink::Read(image+0x1B42010,selector) && blink::Hash(selector.data(),selector.size())==
        "ac20959afacdc9adbdad72a972ad78a56137a08ad86564816756a3bc63323b94";
}
}
