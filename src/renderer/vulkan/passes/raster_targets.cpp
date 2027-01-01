#include "raster_targets.hpp"

#include <shaders/shared/structs.h>

#include <nvvk/default_structs.hpp>
#include <nvvk/gbuffers.hpp>

#include "backend/interfaces/pass_builder.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "scene/resources/scene.hpp"

namespace vkb
{

namespace
{
constexpr std::array<RenderOutput, kMaxRasterTargets> kTargets = {
    RenderOutput::Linear,      RenderOutput::Normal,
    RenderOutput::Albedo,      RenderOutput::Unshadowed,
    RenderOutput::ShadowRatio, RenderOutput::SkyLight};

/**********************************************************/
uint32_t targetCount(const GraphFeatures& features)
/**********************************************************/
{
  return features.splitLighting ? kMaxRasterTargets : kUnsplitRasterTargets;
}
}  // namespace

/**********************************************************/
void declareRasterTargets(PassBuilder& builder)
/**********************************************************/
{
  for (uint32_t i = 0; i < targetCount(builder.features()); ++i)
    builder.write(kTargets[i], PipelineStage::RenderTarget,
                  ResourceState::RenderTarget);
}

/**********************************************************/
RasterTargets rasterTargets(const VulkanRenderContext& ctx)
/**********************************************************/
{
  const shaderio::Light& light = ctx.sceneResources->sceneInfo.light;

  RasterTargets targets;
  targets.count = targetCount(ctx.features);
  for (uint32_t i = 0; i < targets.count; ++i)
  {
    VkRenderingAttachmentInfo& attachment = targets.attachments[i];
    attachment = DEFAULT_VkRenderingAttachmentInfo;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.imageView = ctx.gBuffers->getColorImageView(kTargets[i]);
    attachment.clearValue = {.color = {0.0f, 0.0f, 0.0f, 0.0f}};
    if (kTargets[i] == RenderOutput::Linear)
    {
      // The sky pass has already drawn the background
      if (light.useSky || light.useEnv)
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
      attachment.clearValue.color = {light.backgroundColor.x,
                                     light.backgroundColor.y,
                                     light.backgroundColor.z, 1.0f};
    }
    else if (kTargets[i] == RenderOutput::ShadowRatio)
      attachment.clearValue.color = {1.0f, 1.0f, 1.0f, 1.0f};
  }
  return targets;
}

/**********************************************************/
void cmdSetRasterTargetState(VkCommandBuffer cmd)
/**********************************************************/
{
  const std::array<VkBool32, kMaxRasterTargets> blendEnables{};
  vkCmdSetColorBlendEnableEXT(cmd, 0, kMaxRasterTargets, blendEnables.data());

  std::array<VkColorComponentFlags, kMaxRasterTargets> writeMasks;
  writeMasks.fill(VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT);
  vkCmdSetColorWriteMaskEXT(cmd, 0, kMaxRasterTargets, writeMasks.data());
}

}  // namespace vkb
