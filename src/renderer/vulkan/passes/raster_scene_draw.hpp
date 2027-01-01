#pragma once

#include <shaders/shared/structs.h>

#include "core/frustum.hpp"
#include "renderer/vulkan/vulkan_scene_asset_manager.hpp"
#include "scene/resources/scene.hpp"

namespace vkb
{

enum class RasterInstances
{
  eOpaque,
  eCutout  // Have holes, so they need the fragment shader
};

/**********************************************************/
inline uint32_t drawRasterScene(VkCommandBuffer cmd, VkPipelineLayout layout,
                                const scene::Scene& scene,
                                const glm::mat4& viewProjMatrix,
                                const VulkanSceneAssetManager& assets,
                                shaderio::PushConstant constants,
                                RasterInstances drawn)
/**********************************************************/
{
  const auto frustum = core::extractFrustumPlanes(viewProjMatrix);
  const VkPushConstantsInfo pushInfo{.sType =
                                         VK_STRUCTURE_TYPE_PUSH_CONSTANTS_INFO,
                                     .layout = layout,
                                     .stageFlags = VK_SHADER_STAGE_ALL_GRAPHICS,
                                     .offset = 0,
                                     .size = sizeof(shaderio::PushConstant),
                                     .pValues = &constants};
  uint32_t culled = 0;
  for (size_t i = 0; i < scene.instances.size(); ++i)
  {
    const auto& instance = scene.instances[i];
    if (scene.isCutout(instance) != (drawn == RasterInstances::eCutout))
    {
      continue;
    }
    const auto& mesh = scene.meshes[instance.meshIndex];
    if (!core::isAABBInsideFrustum(frustum, mesh.bbox.min, mesh.bbox.max,
                                   instance.transform))
    {
      ++culled;
      continue;
    }
    constants.instanceIndex = int(i);
    vkCmdPushConstants2(cmd, &pushInfo);
    const auto& buffer = assets.getBufferFromIndex(instance.meshIndex);
    vkCmdBindIndexBuffer(cmd, buffer.buffer, mesh.triMesh.indices.offset,
                         VkIndexType(mesh.indexType));
    vkCmdDrawIndexed(cmd, mesh.triMesh.indices.count, 1, 0, 0, 0);
  }
  return culled;
}

}  // namespace vkb
