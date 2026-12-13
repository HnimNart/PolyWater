#pragma once

#include <cstdint>

#include "../models/optimizer.hpp"

namespace scene
{
struct LightmapUvMesh;
struct Scene;

OptimizedPayload buildLightmapMesh(const Scene& scene, uint32_t meshIndex,
                                   const LightmapUvMesh& lightmap);
}  // namespace scene
