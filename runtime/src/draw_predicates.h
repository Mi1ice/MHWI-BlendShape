#pragma once

#include <d3d12.h>

namespace mhwi {

// Each draw clears its own value after disabling predication. A submission
// without an enabling command therefore still executes the game's draw.
inline void write_draw_predicates(ID3D12GraphicsCommandList* list, ID3D12Resource* predicates,
                                  ID3D12Resource* zero_and_one, UINT64 offset, UINT count, bool enabled) {
    D3D12_RESOURCE_BARRIER change{};
    change.Transition = {predicates, 0, D3D12_RESOURCE_STATE_PREDICATION, D3D12_RESOURCE_STATE_COPY_DEST};
    list->ResourceBarrier(1, &change);
    for (UINT i = 0; i < count; ++i)
        list->CopyBufferRegion(predicates, offset + i * sizeof(UINT64), zero_and_one,
                               enabled ? sizeof(UINT64) : 0, sizeof(UINT64));
    change.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    change.Transition.StateAfter = D3D12_RESOURCE_STATE_PREDICATION;
    list->ResourceBarrier(1, &change);
}

} // namespace mhwi
