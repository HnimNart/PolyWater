#include "vulkan_taa_pass.hpp"

#include <shaders/shared/taa.h>

#include <nvvk/barriers.hpp>
#include <nvvk/check_error.hpp>
#include <nvvk/compute_pipeline.hpp>
#include <nvvk/debug_util.hpp>
#include <nvvk/specialization.hpp>

#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "scene/resources/scene.hpp"

namespace vkb
{

/**********************************************************/
VulkanTaaPass::VulkanTaaPass(VulkanContextManager* contextManager) :
    m_contextManager(contextManager)
/**********************************************************/
{
}

/**********************************************************/
void VulkanTaaPass::init()
/**********************************************************/
{
  createDescriptorLayout();
  createComputePipeline();
}

/**********************************************************/
void VulkanTaaPass::deinit()
/**********************************************************/
{
  VkDevice device = m_contextManager->getDevice();
  vkDestroyPipeline(device, m_pipeline, nullptr);
  vkDestroyPipelineLayout(device, m_pipelineLayout, nullptr);
  m_descPack.deinit();
}

/**********************************************************/
void VulkanTaaPass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.read(builder.features().litImage, PipelineStage::Compute,
               ResourceState::ShaderResource);
  builder.read(RenderOutput::DepthBuffer, PipelineStage::Compute,
               ResourceState::ShaderResource);
  // The history is left out, because the graph only knows about one frame. It
  // always stays in the general layout.
  builder.write(RenderOutput::Antialiased, PipelineStage::Compute,
                ResourceState::General);
}

/**********************************************************/
void VulkanTaaPass::createDescriptorLayout()
/**********************************************************/
{
  nvvk::DescriptorBindings bindings;
  bindings.addBinding(shaderio::eTaaInColor, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                      1, VK_SHADER_STAGE_COMPUTE_BIT);
  bindings.addBinding(shaderio::eTaaInDepth, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                      1, VK_SHADER_STAGE_COMPUTE_BIT);
  bindings.addBinding(shaderio::eTaaInHistory,
                      VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                      VK_SHADER_STAGE_COMPUTE_BIT);
  bindings.addBinding(shaderio::eTaaOutColor, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                      1, VK_SHADER_STAGE_COMPUTE_BIT);
  m_descPack.init(bindings, m_contextManager->getDevice(), 0,
                  VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR);
}

/**********************************************************/
void VulkanTaaPass::createComputePipeline()
/**********************************************************/
{
  VkDevice device = m_contextManager->getDevice();

  const VkPushConstantRange pushRange{.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
                                      .size = sizeof(shaderio::TaaPush)};
  const VkPipelineLayoutCreateInfo layoutInfo{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = m_descPack.getLayoutPtr(),
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &pushRange};
  NVVK_CHECK(
      vkCreatePipelineLayout(device, &layoutInfo, nullptr, &m_pipelineLayout));
  NVVK_DBG_NAME(m_pipelineLayout);

  const VkShaderModuleCreateInfo moduleInfo =
      VulkanSlangCompiler::instance().compile("taa.slang");
  nvvk::Specialization specialization;
  specialization.add(0, int32_t(m_contextManager->getWorkgroupSizes().compute));

  const VkComputePipelineCreateInfo pipelineInfo{
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .pNext = &moduleInfo,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .pName = "main",
                .pSpecializationInfo = specialization.getSpecializationInfo()},
      .layout = m_pipelineLayout};
  NVVK_CHECK(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo,
                                      nullptr, &m_pipeline));
  NVVK_DBG_NAME(m_pipeline);
}

/**********************************************************/
void VulkanTaaPass::execute(IRenderContext& ctx)
/**********************************************************/
{
  const auto& vkCtx = VulkanRenderContext::get(ctx);
  const nvvk::GBuffer* gBuffers = vkCtx.gBuffers;
  VkCommandBuffer cmd = vkCtx.cmdBuffer;

#ifdef PROFILE_APP
  core::ProfilerTimeline::FrameSectionID _profId{};
  const bool _profActive = (m_gpuTimer != nullptr);
  if (_profActive)
    _profId = m_gpuTimer->cmdFrameBeginSection(cmd, std::string(name()));
#endif
  NVVK_DBG_SCOPE(cmd);

  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);

  nvvk::WriteSetContainer write{};
  write.append(m_descPack.makeWrite(shaderio::eTaaInColor),
               gBuffers->getColorImageView(vkCtx.features.litImage),
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  write.append(m_descPack.makeWrite(shaderio::eTaaInDepth),
               gBuffers->getDepthImageView(),
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  write.append(
      m_descPack.makeWrite(shaderio::eTaaInHistory),
      gBuffers->getDescriptorImageInfo(RenderOutput::AntialiasedPreviousFrame));
  write.append(m_descPack.makeWrite(shaderio::eTaaOutColor),
               gBuffers->getColorImageView(RenderOutput::Antialiased),
               VK_IMAGE_LAYOUT_GENERAL);
  vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            m_pipelineLayout, 0, write.size(), write.data());

  // The history is only usable if it is from the previous frame and has the
  // same size
  const VkExtent2D size = gBuffers->getSize();
  const bool historyValid = vkCtx.frameNumber == m_previousFrame + 1 &&
                            size.width == m_previousSize.width &&
                            size.height == m_previousSize.height;
  // In double precision, so that nothing moves while the camera stands still
  const glm::dmat4 viewProj(vkCtx.sceneResources->sceneInfo.viewProjMatrix);
  const shaderio::TaaPush push{
      .reprojection = glm::mat4(m_previousViewProj * glm::inverse(viewProj)),
      .jitter = vkCtx.cameraJitter,
      .historyValid = historyValid};
  m_previousViewProj = viewProj;
  m_previousFrame = vkCtx.frameNumber;
  m_previousSize = size;
  vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                     sizeof(push), &push);

  const VkExtent2D groups =
      nvvk::getGroupCounts(size, m_contextManager->getWorkgroupSizes().compute);
  vkCmdDispatch(cmd, groups.width, groups.height, 1);

  copyToPreviousFrame(vkCtx);

#ifdef PROFILE_APP
  if (_profActive)
    m_gpuTimer->cmdFrameEndSection(cmd, _profId);
#endif
}

/**********************************************************/
void VulkanTaaPass::copyToPreviousFrame(const VulkanRenderContext& ctx) const
/**********************************************************/
{
  nvvk::cmdMemoryBarrier(
      ctx.cmdBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
      VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_SHADER_WRITE_BIT,
      VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);

  const VkExtent2D size = ctx.gBuffers->getSize();
  const VkImageSubresourceLayers layers{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                        .layerCount = 1};
  const VkImageCopy region{.srcSubresource = layers,
                           .dstSubresource = layers,
                           .extent = {size.width, size.height, 1}};
  vkCmdCopyImage(
      ctx.cmdBuffer, ctx.gBuffers->getColorImage(RenderOutput::Antialiased),
      VK_IMAGE_LAYOUT_GENERAL,
      ctx.gBuffers->getColorImage(RenderOutput::AntialiasedPreviousFrame),
      VK_IMAGE_LAYOUT_GENERAL, 1, &region);

  // For this pass in the next frame. The graph only knows about the compute
  // stage, so what comes next waits for that.
  nvvk::cmdMemoryBarrier(ctx.cmdBuffer, VK_PIPELINE_STAGE_2_COPY_BIT,
                         VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT,
                         VK_ACCESS_2_SHADER_READ_BIT);
}

}  // namespace vkb
