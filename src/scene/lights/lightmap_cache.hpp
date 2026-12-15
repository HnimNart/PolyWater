#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "core/image.hpp"
#include "lightmap_uv.hpp"

namespace scene
{
struct CachedLightmapMesh
{
  std::string name;
  LightmapUvMesh uv;
};
struct CachedLightmapInstance
{
  std::string name;
  std::string meshName;
  core::Image image;
};
struct LightmapUvCache
{
  std::string fingerprint;
  uint32_t resolution = 0;
  uint32_t padding = 0;
  std::vector<CachedLightmapMesh> meshes;
};
struct LightmapCache
{
  std::string fingerprint;
  uint32_t resolution = 0;
  uint32_t samples = 0;
  uint32_t bounces = 0;
  float maxIrradiance = 10.0f;
  std::optional<bool> misEnabled;
  uint32_t padding = 0;
  std::vector<CachedLightmapMesh> meshes;
  std::vector<CachedLightmapInstance> instances;
};

void saveLightmapCache(const std::filesystem::path& path,
                       const LightmapCache& cache);
std::optional<LightmapCache>
loadLightmapCache(const std::filesystem::path& path,
                  const std::string& fingerprint);
void saveLightmapUvCache(const std::filesystem::path& path,
                         const LightmapUvCache& cache);
std::optional<LightmapUvCache>
loadLightmapUvCache(const std::filesystem::path& path,
                    const std::string& fingerprint);
}  // namespace scene
