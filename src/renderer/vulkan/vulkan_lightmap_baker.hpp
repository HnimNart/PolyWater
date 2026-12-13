#pragma once

#include <memory>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "scene/lights/lightmap_surface.hpp"

namespace scene
{
class SceneResourcesManager;
}

class ShaderManager;

namespace vkb
{
class VulkanAccelerationStructures;
class VulkanContextManager;
class VulkanRayTracePass;
class VulkanSceneAssetManager;

class VulkanLightmapBaker
{
public:
  VulkanLightmapBaker(VulkanContextManager& context,
                      VulkanSceneAssetManager& assets,
                      VulkanAccelerationStructures& acceleration,
                      ShaderManager& shaderManager);
  ~VulkanLightmapBaker();

  VulkanLightmapBaker(const VulkanLightmapBaker&) = delete;
  VulkanLightmapBaker& operator=(const VulkanLightmapBaker&) = delete;

  std::vector<glm::vec4> bake(
      const scene::SceneResourcesManager& scene, uint32_t width, uint32_t height,
      std::span<const scene::LightmapSurfaceSample> surface, int samples,
      int bounces, uint32_t padding, uint32_t rowOffset,
      float maxIrradiance);

private:
  VulkanContextManager& m_context;
  VulkanSceneAssetManager& m_assets;
  VulkanAccelerationStructures& m_acceleration;
  ShaderManager& m_shaderManager;
  std::unique_ptr<VulkanRayTracePass> m_pipeline;
};
}  // namespace vkb
