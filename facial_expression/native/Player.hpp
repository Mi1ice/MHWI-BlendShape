#pragma once
#include "Memory.hpp"

namespace facial_expression::native {
// Supplied by the host. A reused address can belong to a new selection.
struct Selection {
    uint64_t target{};
    uintptr_t player{};
    bool operator==(const Selection&) const = default;
};
}
