#include <cstdint>

// In its own translation unit, with no link-time optimization.
extern "C" __declspec(noinline) uint32_t owned_score(uint32_t a, uint32_t b) {
    return (7u * a + 11u * b) ^ ((a + 19u) * (b + 5u));
}
