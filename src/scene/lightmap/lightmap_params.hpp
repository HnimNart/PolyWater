#pragma once

#include "lightmap_surface.hpp"

namespace shaderio
{
struct SceneInfo;
}

namespace scene
{
// Scene info and surface are borrowed for the synchronous bake call.
struct LightmapBakeParams
{
  const shaderio::SceneInfo& sceneInfo;
  uint32_t width;
  uint32_t height;
  std::span<const LightmapSurfaceSample> surface;
  int samples;
  int bounces;
  uint32_t padding;
  uint32_t rowOffset;
  float maxIrradiance;
  bool misEnabled;
};

}  // namespace scene
