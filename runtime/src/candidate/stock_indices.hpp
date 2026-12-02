#pragma once
#include <cstdint>

// At 2262CDE only the vertex object has been stored. Carry the invocation
// identity to 2262D81, immediately after this loader stores the index object.
struct PendingIndices {
    uintptr_t model{},frame{},records{},vertex{};
    uint64_t load{};
    bool matches(uintptr_t m, uintptr_t f, uintptr_t r, uintptr_t v, uint64_t generation,
                 uintptr_t storedIndex, uintptr_t returnedIndex) const {
        return load && model==m && frame==f && records==r && vertex==v &&
               generation==load && storedIndex && storedIndex==returnedIndex;
    }
};
