#pragma once

#include <shaders/shared/structs.h>

#include "core/frustum.hpp"
#include "renderer/vulkan/vulkan_scene_asset_manager.hpp"

namespace vkb
{

/**********************************************************/
inline uint32_t drawRasterScene(VkCommandBuffer cmd, VkPipelineLayout layout,
                                const scene::Scene& scene,
                                const VulkanSceneAssetManager& assets,
                                shaderio::PushConstant constants,
                                bool positionOnly = false)
/**********************************************************/
{
  const auto frustum =
      core::extractFrustumPlanes(scene.sceneInfo.viewProjMatrix);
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
    const auto& mesh = scene.meshes[instance.meshIndex];
    if (!core::isAABBInsideFrustum(frustum, mesh.bbox.min, mesh.bbox.max,
                                   instance.transform))
    {
      ++culled;
      continue;
    }
    if (!positionOnly)
      // TODO precompute this on change instead of every frame
      constants.normalMatrix =
          glm::transpose(glm::inverse(glm::mat3(instance.transform)));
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
