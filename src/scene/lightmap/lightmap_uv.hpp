#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "shaders/shared/structs.h"

namespace scene
{

struct LightmapUvVertex
{
  glm::vec2 uv;
  uint32_t sourceVertex;
  uint32_t chart;
};

struct LightmapUvMesh
{
  std::vector<LightmapUvVertex> vertices;
  std::vector<uint32_t> indices;
  uint32_t width = 0;
  uint32_t height = 0;
  size_t skippedDegenerateTriangles = 0;
};

struct LightmapGeometry
{
  std::vector<glm::vec3> positions;
  std::vector<glm::vec3> normals;
  std::vector<uint32_t> indices;
};

LightmapGeometry readLightmapGeometry(
    const std::vector<shaderio::MeshPrimitive>& meshes,
    const std::vector<std::vector<uint8_t>>& meshData, uint32_t meshIndex);

// Output vertices reference input vertices so all attributes can be remapped
// when UV seams split a vertex. UVs are normalized to the returned atlas size.
LightmapUvMesh generateLightmapUvs(std::span<const glm::vec3> positions,
                                   std::span<const uint32_t> indices,
                                   uint32_t resolution, uint32_t padding,
                                   const std::function<bool(int, int)>& progress = {});

LightmapUvMesh generateLightmapUvs(
    const std::vector<shaderio::MeshPrimitive>& meshes,
    const std::vector<std::vector<uint8_t>>& meshData, uint32_t meshIndex,
    uint32_t resolution, uint32_t padding);

}  // namespace scene
