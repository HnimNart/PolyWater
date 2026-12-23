#pragma once

#include <cstddef>
#include <cstdint>

#include "shaders/shared/structs.h"

namespace scene
{

class SceneResourcesManager;

struct GeometryCount
{
  uint64_t triangles = 0;
  uint64_t vertices = 0;
  uint64_t meshlets = 0;
};

struct SceneStats
{
  GeometryCount loaded;  // Every mesh once
  GeometryCount placed;  // Every mesh once for each of its instances

  size_t instances = 0;
  size_t meshes = 0;
  size_t unusedMeshes = 0;  // Loaded, but without an instance
  size_t materials = 0;
  size_t textures = 0;

  size_t pointLights = 0;
  size_t spotLights = 0;
  size_t directionalLights = 0;
  uint64_t emissiveTriangles = 0;

  // World space bounds of the instances. Empty (min > max) without geometry.
  shaderio::BoundingBox bounds;

  size_t meshBytes = 0;
  size_t textureBytes = 0;  // Uncompressed and without mipmaps
  size_t envmapBytes = 0;   // Same, and 0 if the environment map is not in use
};

SceneStats computeSceneStats(const SceneResourcesManager& resources);

}  // namespace scene
