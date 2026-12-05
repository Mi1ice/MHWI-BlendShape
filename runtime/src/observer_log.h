#pragma once
#include <windows.h>
#include <atomic>
#include "utf8_prefix.h"
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {
std::atomic<HANDLE> observer_output{INVALID_HANDLE_VALUE};

template<class... Args>
void log(const char* format, Args... args) noexcept {
    const auto file = observer_output.load();
    if (file == INVALID_HANDLE_VALUE) return;
    char line[512]{};
    int length = _snprintf_s(line, sizeof(line), _TRUNCATE, format, args...);
    if (length < 0) {
        size_t end = strnlen_s(line, sizeof(line));
        if (!end) return;
        end = mhwi::utf8_prefix({line,end}, sizeof(line)-5);
        memcpy(line+end, "...\n", 4);
        length = static_cast<int>(end + 4);
    }
    mhwi::sanitize_utf8(line,static_cast<size_t>(length));
    DWORD written{};
    WriteFile(file, line, static_cast<DWORD>(length), &written, nullptr);
}

// label is owned by the catalogue before failure. Both hashing and output use bounded storage.
void log_author(const char* stage, const char* label, const char* reason,
                uint64_t requested = 0, uint64_t available = 0) noexcept {
    if (observer_output.load() == INVALID_HANDLE_VALUE) return;
    uint64_t id = 14695981039346656037ull;
    const char* end = label;
    for (; *end; ++end) id = (id ^ static_cast<unsigned char>(*end)) * 1099511628211ull;
    auto tail = end-label > 152 ? end-152 : label;
    while ((static_cast<unsigned char>(*tail) & 0xc0) == 0x80) ++tail;
    log("equipment stage=%s file_id=%016llx request=%llu available=%llu file=%s reason=%s\n",
        stage, id, requested, available, tail, reason);
}
}
