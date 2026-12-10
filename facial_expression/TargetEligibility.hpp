#pragma once
#include "../runtime/include/equipment_api.h"
#include <string_view>

namespace facial_expression {
// FE-001 audited the complete skin and skeleton of this one LOD 0 mesh.
inline constexpr std::string_view auditedModel = "pl/f_equip/pl004_0000/helm/mod/f_helm004_0000.mod3";
inline constexpr uint32_t auditedMesh = 2;

inline bool matchesDigest(const uint8_t (&digest)[32], std::string_view hex) {
    constexpr char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof(digest); ++i)
        if (digits[digest[i] >> 4] != hex[2*i] || digits[digest[i] & 15] != hex[2*i+1]) return false;
    return true;
}

inline bool eligible(const MHWI_MeshEvidence& evidence) {
    return evidence.id && evidence.record == 2 && evidence.vertex_bytes == 189000 &&
        evidence.bone_bytes == 96 * 24 && evidence.mapping_bytes == 512 &&
        matchesDigest(evidence.vertices, "70ec1d41b853d7cb7f851ed7ab67cf44814faeb6912e15b2c752e3bec55ff6da") &&
        matchesDigest(evidence.bones, "94b9e31c42eb4787dec7d53562a96d8f3ec70ed20c58d5578059739f1dc4414b") &&
        matchesDigest(evidence.mapping, "8df48d5c4234299b432fda9cefc53f40997cb7980fc5c15e2329920ecd22e984");
}
}
