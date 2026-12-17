#pragma once

#include <cstdint>

#include "../models/optimizer.hpp"

namespace scene
{
struct LightmapUvMesh;

OptimizedPayload buildLightmapMesh(
    const std::vector<shaderio::MeshPrimitive>& meshes,
    const std::vector<std::vector<uint8_t>>& meshData, uint32_t meshIndex,
    const LightmapUvMesh& lightmap);
}  // namespace scene
