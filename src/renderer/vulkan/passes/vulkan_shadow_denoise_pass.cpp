#include "vulkan_shadow_denoise_pass.hpp"

#include <algorithm>

#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "nvvk/check_error.hpp"
#include "nvvk/debug_util.hpp"

namespace vkb
{

/**********************************************************/
VulkanShadowDenoisePass::VulkanShadowDenoisePass(
    VulkanContextManager* contextManager) :
    m_contextManager(contextManager)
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
  builder.write(RenderOutput::AccumLinear, PipelineStage::Compute,
                ResourceState::General);
  builder.write(RenderOutput::Denoised, PipelineStage::Compute,
                ResourceState::General);
}

/**********************************************************/
void VulkanShadowDenoisePass::createDescriptorLayout()
/**********************************************************/
{
  nvvk::DescriptorBindings bindings;
  bindings.addBinding(0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1,
                      VK_SHADER_STAGE_COMPUTE_BIT);  // inLinear
  bindings.addBinding(1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1,
                      VK_SHADER_STAGE_COMPUTE_BIT);  // inNormal
  bindings.addBinding(2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1,
                      VK_SHADER_STAGE_COMPUTE_BIT);  // inAlbedo
  bindings.addBinding(3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1,
                      VK_SHADER_STAGE_COMPUTE_BIT);  // inDepth
  bindings.addBinding(4, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1,
                      VK_SHADER_STAGE_COMPUTE_BIT);  // outDenoised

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
  pcRange.size = sizeof(int32_t) * 6;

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
void VulkanShadowDenoisePass::execute(IRenderContext& ctx)
/**********************************************************/
{
  const auto& vkCtx = VulkanRenderContext::get(ctx);
  VkCommandBuffer cmd = vkCtx.cmdBuffer;
  const nvvk::GBuffer* gBuffers = vkCtx.gBuffers;

#ifdef PROFILE_APP
  core::ProfilerTimeline::FrameSectionID _profId{};
  const bool _profActive = (m_gpuTimer != nullptr);
  if (_profActive)
    _profId = m_gpuTimer->cmdFrameBeginSection(cmd, std::string(name()));
#endif

  NVVK_DBG_SCOPE(cmd);

  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);

  const VkExtent2D& size = gBuffers->getSize();
  uint32_t groupCountX = (size.width + 15) / 16;
  uint32_t groupCountY = (size.height + 15) / 16;

  struct ShadowDenoisePush
  {
    int32_t stepSize;
    int32_t isFirstPass;
    int32_t isLastPass;
    float spatialSigma;
    float normalPower;
    float depthScale;
  };

  const shaderio::RasterParams& rp = vkCtx.pushValues.rasterParams;

  auto dispatchPass = [&](RenderOutput src, RenderOutput dst, int32_t step,
                          int32_t isFirst, int32_t isLast)
  {
    nvvk::WriteSetContainer write{};
    write.append(m_descPack.makeWrite(0), gBuffers->getColorImageView(src),
                 VK_IMAGE_LAYOUT_GENERAL);
    write.append(m_descPack.makeWrite(1),
                 gBuffers->getColorImageView(RenderOutput::Normal),
                 VK_IMAGE_LAYOUT_GENERAL);
    write.append(m_descPack.makeWrite(2),
                 gBuffers->getColorImageView(RenderOutput::Albedo),
                 VK_IMAGE_LAYOUT_GENERAL);
    write.append(m_descPack.makeWrite(3), gBuffers->getDepthImageView(),
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    write.append(m_descPack.makeWrite(4), gBuffers->getColorImageView(dst),
                 VK_IMAGE_LAYOUT_GENERAL);

    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                              m_pipelineLayout, 0, write.size(), write.data());

    ShadowDenoisePush push{step,
                           isFirst,
                           isLast,
                           rp.shadowDenoiseSpatialSigma,
                           rp.shadowDenoiseNormalPower,
                           rp.shadowDenoiseDepthScale};
    vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                       sizeof(ShadowDenoisePush), &push);

    vkCmdDispatch(cmd, groupCountX, groupCountY, 1);
  };

  auto imageBarrier = [&](RenderOutput target)
  {
    VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        .srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        .dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
        .newLayout = VK_IMAGE_LAYOUT_GENERAL,
        .image = gBuffers->getColorImage(target),
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkDependencyInfo depInfo{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                             .imageMemoryBarrierCount = 1,
                             .pImageMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(cmd, &depInfo);
  };

  if (rp.shadowDenoiserEnabled == 0)
  {
    dispatchPass(RenderOutput::Linear, RenderOutput::Denoised, 0, 1, 1);
  }
  else
  {
    int32_t numPasses = std::clamp(rp.shadowDenoisePasses, 1, 7);
    for (int32_t i = 0; i < numPasses; ++i)
    {
      int32_t isFirst = (i == 0) ? 1 : 0;
      int32_t isLast = (i == numPasses - 1) ? 1 : 0;
      RenderOutput dst = ((numPasses - 1 - i) % 2 == 0)
                             ? RenderOutput::Denoised
                             : RenderOutput::AccumLinear;
      RenderOutput src =
          (i == 0) ? RenderOutput::Linear
                   : (dst == RenderOutput::Denoised ? RenderOutput::AccumLinear
                                                    : RenderOutput::Denoised);

      dispatchPass(src, dst, 1 << i, isFirst, isLast);
      if (!isLast)
      {
        imageBarrier(dst);
      }
    }
  }

#ifdef PROFILE_APP
  if (_profActive)
    m_gpuTimer->cmdFrameEndSection(cmd, _profId);
#endif
}

}  // namespace vkb
