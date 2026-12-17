#pragma once

#include <memory>
#include <vector>

#include <glm/glm.hpp>

#include "scene/lightmap/lightmap_params.hpp"

class ShaderManager;

namespace vkb
{
class VulkanAccelerationStructures;
class VulkanContextManager;
class VulkanSceneAssetManager;
class VulkanPipelineManager;
class VulkanRayTracePass;

class VulkanLightmapBaker
{
public:
  VulkanLightmapBaker(VulkanContextManager& context,
                      VulkanSceneAssetManager& assets,
                      VulkanAccelerationStructures& acceleration,
                      ShaderManager& shaderManager,
                      VulkanPipelineManager& pipelineManager);
  ~VulkanLightmapBaker();

  VulkanLightmapBaker(const VulkanLightmapBaker&) = delete;
  VulkanLightmapBaker& operator=(const VulkanLightmapBaker&) = delete;

  std::vector<glm::vec4> bake(const scene::LightmapBakeParams& params);

private:
  VulkanContextManager& m_context;
  VulkanSceneAssetManager& m_assets;
  VulkanAccelerationStructures& m_acceleration;
  ShaderManager& m_shaderManager;
  VulkanPipelineManager& m_pipelineManager;
  std::unique_ptr<VulkanRayTracePass> m_rayTracePass;
};

}  // namespace vkb
