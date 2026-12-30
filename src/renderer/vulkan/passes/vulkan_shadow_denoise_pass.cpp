#include "vulkan_shadow_denoise_pass.hpp"

#include <shaders/shared/shadow_denoise.h>

#include <algorithm>
#include <array>

#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "nvvk/check_error.hpp"
#include "nvvk/debug_util.hpp"
#include "renderer/graph_features.hpp"

namespace vkb
{

/**********************************************************/
VulkanShadowDenoisePass::VulkanShadowDenoisePass(
    VulkanContextManager* contextManager) : m_contextManager(contextManager)
/**********************************************************/
{
}

/**********************************************************/
void VulkanShadowDenoisePass::init()
/**********************************************************/
{
  createDescriptorLayout();
  createComputePipeline();
}

/**********************************************************/
void VulkanShadowDenoisePass::deinit()
/**********************************************************/
{
  VkDevice device = m_contextManager->getDevice();
  vkDestroyPipeline(device, m_pipeline, nullptr);
  vkDestroyPipelineLayout(device, m_pipelineLayout, nullptr);
  m_descPack.deinit();
}

/**********************************************************/
void VulkanShadowDenoisePass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.read(RenderOutput::Linear, PipelineStage::Compute,
               ResourceState::General);
  builder.read(RenderOutput::Normal, PipelineStage::Compute,
               ResourceState::General);
  builder.read(RenderOutput::Albedo, PipelineStage::Compute,
               ResourceState::General);
  builder.read(RenderOutput::DepthBuffer, PipelineStage::Compute,
               ResourceState::ShaderResource);
  builder.read(RenderOutput::Unshadowed, PipelineStage::Compute,
               ResourceState::General);
  // Read first, then reused as blur targets. General covers both.
  builder.write(RenderOutput::ShadowRatio, PipelineStage::Compute,
                ResourceState::General);
  builder.write(RenderOutput::SkyLight, PipelineStage::Compute,
                ResourceState::General);
  builder.write(RenderOutput::ShadowRatioScratch, PipelineStage::Compute,
                ResourceState::General);
  builder.write(RenderOutput::SkyLightScratch, PipelineStage::Compute,
                ResourceState::General);
  builder.write(RenderOutput::Denoised, PipelineStage::Compute,
                ResourceState::General);
}

/**********************************************************/
void VulkanShadowDenoisePass::createDescriptorLayout()
/**********************************************************/
{
  nvvk::DescriptorBindings bindings;
  for (uint32_t i = 0; i < shaderio::eShadowDenoiseBindingCount; ++i)
  {
    bindings.addBinding(i,
                        i < shaderio::eOutShadowRatio
                            ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
                            : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                        1, VK_SHADER_STAGE_COMPUTE_BIT);
  }
  m_descPack.init(bindings, m_contextManager->getDevice(), 0,
                  VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR);
}

/**********************************************************/
void VulkanShadowDenoisePass::createComputePipeline()
/**********************************************************/
{
  VkDevice device = m_contextManager->getDevice();
  VkDescriptorSetLayout dsetLayout = m_descPack.getLayout();

  VkPushConstantRange pcRange{};
  pcRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
  pcRange.offset = 0;
  pcRange.size = sizeof(shaderio::ShadowDenoisePush);

  VkPipelineLayoutCreateInfo layoutInfo{
      VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layoutInfo.setLayoutCount = 1;
  layoutInfo.pSetLayouts = &dsetLayout;
  layoutInfo.pushConstantRangeCount = 1;
  layoutInfo.pPushConstantRanges = &pcRange;

  NVVK_CHECK(
      vkCreatePipelineLayout(device, &layoutInfo, nullptr, &m_pipelineLayout));

  VkShaderModuleCreateInfo moduleInfo =
      VulkanSlangCompiler::instance().compile("shadow_denoise.slang");

  VkComputePipelineCreateInfo pipelineInfo{
      VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
  pipelineInfo.stage.sType =
      VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  pipelineInfo.stage.pNext = &moduleInfo;
  pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
  pipelineInfo.stage.module = VK_NULL_HANDLE;
  pipelineInfo.stage.pName = "main";
  pipelineInfo.layout = m_pipelineLayout;

  NVVK_CHECK(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo,
                                      nullptr, &m_pipeline));
}

/**********************************************************/
void VulkanShadowDenoisePass::dispatch(const VulkanRenderContext& ctx,
                                       shaderio::ShadowDenoiseStep step,
                                       const LightingImages& source,
                                       const LightingImages& target,
                                       int32_t sampleSpacing) const
/**********************************************************/
{
  VkCommandBuffer cmd = ctx.cmdBuffer;
  const nvvk::GBuffer* gBuffers = ctx.gBuffers;
  const ShadowDenoiseSettings& settings = ctx.shadowDenoise;

  // In the order of shaderio::BindShadowDenoise
  const std::array<RenderOutput, shaderio::eShadowDenoiseBindingCount> images{
      RenderOutput::Linear,      RenderOutput::Normal,     RenderOutput::Albedo,
      RenderOutput::DepthBuffer, RenderOutput::Unshadowed, source.shadowRatio,
      source.skyLight,           target.shadowRatio,       target.skyLight,
      RenderOutput::Denoised};

  nvvk::WriteSetContainer write{};
  for (uint32_t i = 0; i < images.size(); ++i)
  {
    if (images[i] == RenderOutput::DepthBuffer)
      write.append(m_descPack.makeWrite(i), gBuffers->getDepthImageView(),
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    else
      write.append(m_descPack.makeWrite(i),
                   gBuffers->getColorImageView(images[i]),
                   VK_IMAGE_LAYOUT_GENERAL);
  }
  vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            m_pipelineLayout, 0, write.size(), write.data());

  const shaderio::ShadowDenoisePush push{
      .step = step,
      .sampleSpacing = sampleSpacing,
      .spatialSigma = settings.spatialSigma,
      .showBuffers = isSplitLightingOutput(ctx.features.shownOutput)};
  vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                     sizeof(push), &push);

  const VkExtent2D& size = gBuffers->getSize();
  vkCmdDispatch(cmd, (size.width + 15) / 16, (size.height + 15) / 16, 1);

  // The graph takes care of what comes after the last step
  if (step != shaderio::ShadowDenoiseStep::eBlurHorizontal &&
      step != shaderio::ShadowDenoiseStep::eBlurVertical)
    return;

  // The next step reads what this one wrote. Every step binds Denoised for
  // writing, although only the last one writes it.
  const std::array<RenderOutput, 3> written{target.shadowRatio, target.skyLight,
                                            RenderOutput::Denoised};
  std::array<VkImageMemoryBarrier2, written.size()> barriers;
  for (size_t i = 0; i < written.size(); ++i)
  {
    barriers[i] = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                   .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                   .srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT,
                   .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                   .dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT |
                                    VK_ACCESS_2_SHADER_WRITE_BIT,
                   .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                   .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                   .image = gBuffers->getColorImage(written[i]),
                   .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  }
  const VkDependencyInfo depInfo{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                 .imageMemoryBarrierCount =
                                     static_cast<uint32_t>(barriers.size()),
                                 .pImageMemoryBarriers = barriers.data()};
  vkCmdPipelineBarrier2(cmd, &depInfo);
}

/**********************************************************/
void VulkanShadowDenoisePass::execute(IRenderContext& ctx)
/**********************************************************/
{
  const auto& vkCtx = VulkanRenderContext::get(ctx);
  VkCommandBuffer cmd = vkCtx.cmdBuffer;

#ifdef PROFILE_APP
  core::ProfilerTimeline::FrameSectionID _profId{};
  const bool _profActive = (m_gpuTimer != nullptr);
  if (_profActive)
    _profId = m_gpuTimer->cmdFrameBeginSection(cmd, std::string(name()));
#endif

  NVVK_DBG_SCOPE(cmd);

  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);

  using Step = shaderio::ShadowDenoiseStep;
  const LightingImages lighting{RenderOutput::ShadowRatio,
                                RenderOutput::SkyLight};
  const LightingImages scratch{RenderOutput::ShadowRatioScratch,
                               RenderOutput::SkyLightScratch};

  const ShadowDenoiseSettings& settings = vkCtx.shadowDenoise;
  if (!settings.enabled)
  {
    // The lighting is only split to show its buffers
    dispatch(vkCtx, Step::eCombine, lighting, scratch);
  }
  else
  {
    const int32_t numPasses = std::clamp(settings.passes, 1, 7);
    for (int32_t i = 0; i < numPasses; ++i)
    {
      const bool isLast = i == numPasses - 1;
      dispatch(vkCtx, Step::eBlurHorizontal, lighting, scratch, 1 << i);
      dispatch(vkCtx,
               isLast ? Step::eBlurVerticalAndCombine : Step::eBlurVertical,
               scratch, lighting, 1 << i);
    }
  }

#ifdef PROFILE_APP
  if (_profActive)
    m_gpuTimer->cmdFrameEndSection(cmd, _profId);
#endif
}

}  // namespace vkb
