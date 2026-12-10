#pragma once
#include <stdint.h>
#include "equipment_slots.h"

#ifdef MHWI_BLEND_SHAPE_EXPORTS
#define MHWI_EQUIPMENT_API __declspec(dllexport)
#else
#define MHWI_EQUIPMENT_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif
typedef struct MHWI_EquipmentInfo {
    uint64_t generation; /* Opaque selection handle for this slot. */
    uint32_t mesh_count;
    char model_path[96];
} MHWI_EquipmentInfo;

enum { MHWI_PREVIEW_REJECTED, MHWI_PREVIEW_LOADED, MHWI_PREVIEW_RETAINED_UNREADABLE,
       MHWI_PREVIEW_RETAINED_INVALID, MHWI_PREVIEW_RETAINED_BASE_MISMATCH,
       MHWI_PREVIEW_RETAINED_TOO_LARGE };
enum { MHWI_DATA_UNCONFIGURED, MHWI_DATA_LOADED, MHWI_DATA_UNREADABLE,
       MHWI_DATA_INVALID, MHWI_DATA_BASE_MISMATCH };
/* Query one LOD 0 mesh on the current wear. Failure leaves status untouched. */
MHWI_EQUIPMENT_API int MHWI_EquipmentMeshStatus(uint64_t handle, uint32_t mesh, uint32_t* status);
/* Startup failures, including files whose target header was lost. Returns UTF-8
   path bytes including NUL, or zero at end. A short path buffer is untouched. */
MHWI_EQUIPMENT_API uint32_t MHWI_EquipmentFileError(uint32_t index, uint32_t* status, char* path, uint32_t capacity);
/* Enumerate slot indices, including equipped models with zero available keys.
   The opaque selection handle changes on re-equip or successful preview reload.
   EquipmentWear returns the stable wear identity for a current selection, or 0 if stale. */
MHWI_EQUIPMENT_API int MHWI_EquipmentAt(uint32_t slot, MHWI_EquipmentInfo* out);
MHWI_EQUIPMENT_API uint64_t MHWI_EquipmentWear(uint64_t handle);
/* Mesh ordinal is zero-based within LOD 0 in MOD3 record order. */
MHWI_EQUIPMENT_API int MHWI_EquipmentMesh(uint64_t handle, uint32_t mesh, uint32_t* key_count);
/* Returns UTF-8 bytes including NUL, or zero for an invalid selection. A short buffer is untouched. */
MHWI_EQUIPMENT_API uint32_t MHWI_EquipmentKeyName(uint64_t handle, uint32_t mesh, uint32_t key,
                                        char* name, uint32_t capacity);
MHWI_EQUIPMENT_API int MHWI_SetEquipmentKey(uint64_t handle, uint32_t mesh, uint32_t key, float weight);
typedef struct MHWI_EquipmentWrite {
    uint64_t handle;
    uint32_t mesh, key;
    float weight;
} MHWI_EquipmentWrite;
enum { MHWI_GROUP_REJECTED, MHWI_GROUP_ACCEPTED, MHWI_GROUP_STALE };
/* Submit a nonempty group. On entry-specific failure failed_part (optional)
   receives the slot to inspect/re-enumerate, otherwise MHWI_EQUIPMENT_SLOTS.
   Duplicate selections take the last value. Accepted weights can be read
   immediately and are sampled together at the next render frame boundary. */
MHWI_EQUIPMENT_API int MHWI_SetEquipmentKeys(const MHWI_EquipmentWrite* writes, uint32_t count, uint32_t* failed_part);
typedef struct MHWI_MeshEvidence {
    uint64_t id; /* Opaque identity of the currently verified resources. */
    uint32_t record, vertex_bytes, bone_bytes, mapping_bytes;
    uint8_t vertices[32], bones[32], mapping[32]; /* SHA-256, raw bytes. */
} MHWI_MeshEvidence;
/* One controller manages the observed mesh and override shared by all clients.
   Poll a loaded LOD 0 mesh with at least one key. The first valid query starts
   observation even with zero base weights. Switching observed meshes releases
   the override. Returns 0 with out untouched until content and draw ownership
   can be verified. */
MHWI_EQUIPMENT_API int MHWI_GetEquipmentMeshEvidence(uint64_t handle, uint32_t mesh, MHWI_MeshEvidence* out);
/* Replace the complete shared override on the verified mesh.
   Only entries matching the evidence and the current local player are accepted.
   accepted, if supplied, receives count bytes. A later valid duplicate wins.
   Renew weights within 100 ms. Zero weight overrides the base value. Omit a key
   to release it, or pass zero count to release all keys without evidence.
   A recorded draw may fall back to original geometry on release. Subsequent
   valid draws use the next ready base sample. Submitted GPU work is final. */
MHWI_EQUIPMENT_API int MHWI_SetEquipmentWeightOverride(uint64_t evidence, uintptr_t player,
    const MHWI_EquipmentWrite* writes, uint32_t count, uint8_t* accepted);
/* Base request weight for this wear, including while an override is active. On failure return 0 and leave out untouched. */
MHWI_EQUIPMENT_API int MHWI_GetEquipmentKeyWeight(uint64_t handle, uint32_t mesh, uint32_t key, float* out);
/* Reload the installed file for a loaded LOD 0 ordinal. Returns MHWI_PREVIEW_*.
   On success reacquire this slot's selection and choose keys by name. */
MHWI_EQUIPMENT_API int MHWI_ReloadEquipmentPreviewChecked(uint64_t handle, uint32_t mesh);
#ifdef __cplusplus
}
#endif

#undef MHWI_EQUIPMENT_API
