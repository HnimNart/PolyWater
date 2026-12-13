#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "lightmap_uv.hpp"

namespace scene
{

struct LightmapSurfaceSample
{
  glm::vec3 position{0.0f};
  glm::vec3 normal{0.0f};
  glm::vec3 geometricNormal{0.0f};
  uint32_t chart = 0;
  bool covered = false;
};

struct LightmapSurface
{
  std::vector<LightmapSurfaceSample> samples;
  size_t skippedUvTriangles = 0;
};

LightmapSurface generateLightmapSurface(
    const LightmapUvMesh& mesh, std::span<const glm::vec3> positions,
    std::span<const glm::vec3> normals, const glm::mat4& transform);

void denoiseLightmap(uint32_t width, uint32_t height,
                     std::span<const LightmapSurfaceSample> surface,
                     std::span<glm::vec4> irradiance, float strength);

void dilateLightmap(uint32_t width, uint32_t height,
                    std::span<const LightmapSurfaceSample> surface,
                    std::span<glm::vec4> irradiance, uint32_t padding);

}  // namespace scene
