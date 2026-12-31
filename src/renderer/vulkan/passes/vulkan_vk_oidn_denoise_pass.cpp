#include "vulkan_vk_oidn_denoise_pass.hpp"

#include <vector>

#include "core/logger.hpp"

namespace vkb
{

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

/**********************************************************/
VkOidnDenoisePass::VkOidnDenoisePass(VulkanContextManager* contextManager,
                                     std::unique_ptr<vkoidn::Context> context) :
    m_contextManager(contextManager), m_context(std::move(context))
/**********************************************************/
{
}

/**********************************************************/
std::unique_ptr<VkOidnDenoisePass>
VkOidnDenoisePass::create(VulkanContextManager* contextManager)
/**********************************************************/
{
  // The optional extensions may not be enabled
  std::vector<const char*> extensions;
  vkoidn::getRequiredDeviceExtensions(contextManager->getInstance(),
                                      contextManager->getPhysicalDevice(),
                                      vkGetInstanceProcAddr, extensions);
  std::erase_if(extensions, [&](const char* name)
                { return !contextManager->hasExtensionEnabled(name); });

  const vkoidn::ContextCreateInfo info{
      .instance = contextManager->getInstance(),
      .physicalDevice = contextManager->getPhysicalDevice(),
      .device = contextManager->getDevice(),
      .getInstanceProcAddr = vkGetInstanceProcAddr,
      .getDeviceProcAddr = vkGetDeviceProcAddr,
      .enabledExtensions = extensions.data(),
      .enabledExtensionCount = static_cast<uint32_t>(extensions.size())};
  std::unique_ptr<vkoidn::Context> context;
  vkoidn::Result result = vkoidn::Context::create(info, context);
  if (result == vkoidn::Result::eSuccess && !context->areImageViewsSupported())
  {
    result = vkoidn::Result::eErrorUnsupportedDevice;
  }
  if (result != vkoidn::Result::eSuccess)
  {
    LOGW("Denoising is turned off: %s\n", vkoidn::getResultString(result));
    return nullptr;
  }
  return std::unique_ptr<VkOidnDenoisePass>(
      new VkOidnDenoisePass(contextManager, std::move(context)));
}

/**********************************************************/
void VkOidnDenoisePass::deinit()
/**********************************************************/
{
  m_contextManager->waitForDeviceIdle();
  m_denoiser.reset();
  m_context.reset();
}

/**********************************************************/
void VkOidnDenoisePass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.read(RenderOutput::Linear, PipelineStage::Compute,
               ResourceState::General);
  builder.read(RenderOutput::Albedo, PipelineStage::Compute,
               ResourceState::General);
  builder.read(RenderOutput::Normal, PipelineStage::Compute,
               ResourceState::General);

  // The graph would discard the last result, so prepareOutput() does the
  // transition. For that, the image has to end every frame in the same state.
  builder.write(RenderOutput::Denoised, PipelineStage::Compute,
                ResourceState::General, true);
  builder.setFinalState(RenderOutput::Denoised, ResourceState::General,
                        PipelineStage::Compute);
}

// ---------------------------------------------------------------------------
// Execution
// ---------------------------------------------------------------------------

/**********************************************************/
void VkOidnDenoisePass::execute(IRenderContext& ctx)
/**********************************************************/
{
  VulkanRenderContext& vkCtx = VulkanRenderContext::get(ctx);
  VkCommandBuffer cmd = vkCtx.cmdBuffer;
  const nvvk::GBuffer& gBuffers = *vkCtx.gBuffers;

#ifdef PROFILE_APP
  core::ProfilerTimeline::FrameSectionID _profId{};
  const bool _profActive = (m_gpuTimer != nullptr);
  if (_profActive)
    _profId = m_gpuTimer->cmdFrameBeginSection(cmd, std::string(name()));
#endif

  const VkExtent2D size = gBuffers.getSize();
  const bool resized =
      size.width != m_size.width || size.height != m_size.height;
  const bool due = m_failed || resized || m_schedule.isDue(vkCtx.denoiseFrame);
  prepareOutput(cmd, gBuffers.getColorImage(RenderOutput::Denoised), !due);

  if (due && !m_failed)
  {
    vkoidn::Result result = vkoidn::Result::eSuccess;
    if (resized)
      result = createDenoiser(cmd, size);
    if (result == vkoidn::Result::eSuccess)
      result = denoise(cmd, gBuffers);

    if (result == vkoidn::Result::eSuccess)
    {
      m_schedule.markDenoised(vkCtx.denoiseFrame);
    }
    else
    {
      LOGW("Denoising is turned off: %s\n", vkoidn::getResultString(result));
      m_failed = true;
    }
  }
  if (m_failed)
  {
    copyLinearToDenoised(cmd, gBuffers);
  }

#ifdef PROFILE_APP
  if (_profActive)
    m_gpuTimer->cmdFrameEndSection(cmd, _profId);
#endif
}

/**********************************************************/
vkoidn::Result VkOidnDenoisePass::createDenoiser(VkCommandBuffer cmd,
                                                 VkExtent2D size)
/**********************************************************/
{
  // Earlier frames may still use the old one
  m_contextManager->waitForDeviceIdle();
  m_denoiser.reset();
  m_size = size;

  const vkoidn::DenoiserCreateInfo info{.width = size.width,
                                        .height = size.height,
                                        .hdr = true,
                                        .albedo = true,
                                        .normal = true,
                                        .quality = vkoidn::Quality::eFast};
  return vkoidn::Denoiser::create(*m_context, cmd, info, m_denoiser);
}

/**********************************************************/
vkoidn::Result VkOidnDenoisePass::denoise(VkCommandBuffer cmd,
                                          const nvvk::GBuffer& gBuffers)
/**********************************************************/
{
  vkoidn::DenoiseInputs inputs;
  inputs.colorView.view = gBuffers.getColorImageView(RenderOutput::Linear);
  inputs.albedoView.view = gBuffers.getColorImageView(RenderOutput::Albedo);
  inputs.normalView.view = gBuffers.getColorImageView(RenderOutput::Normal);
  inputs.outputView.view = gBuffers.getColorImageView(RenderOutput::Denoised);
  return m_denoiser->cmdDenoise(cmd, inputs);
}

/**********************************************************/
void VkOidnDenoisePass::prepareOutput(VkCommandBuffer cmd, VkImage image,
                                      bool keepContents)
/**********************************************************/
{
  // Any stage may have read the image in the last frame
  const VkImageMemoryBarrier2 barrier{
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
      .dstAccessMask =
          VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT,
      .oldLayout =
          keepContents ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED,
      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .image = image,
      .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                           .levelCount = 1,
                           .layerCount = 1}};
  const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                    .imageMemoryBarrierCount = 1,
                                    .pImageMemoryBarriers = &barrier};
  vkCmdPipelineBarrier2(cmd, &dependency);
}

/**********************************************************/
void VkOidnDenoisePass::copyLinearToDenoised(VkCommandBuffer cmd,
                                             const nvvk::GBuffer& gBuffers)
/**********************************************************/
{
  // The graph only knows about the compute stage
  const auto addBarrier =
      [cmd](VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
            VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess)
  {
    const VkMemoryBarrier2 barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                   .srcStageMask = srcStage,
                                   .srcAccessMask = srcAccess,
                                   .dstStageMask = dstStage,
                                   .dstAccessMask = dstAccess};
    const VkDependencyInfo dependency{.sType =
                                          VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                      .memoryBarrierCount = 1,
                                      .pMemoryBarriers = &barrier};
    vkCmdPipelineBarrier2(cmd, &dependency);
  };

  addBarrier(VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
             VK_ACCESS_2_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT,
             VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);

  const VkImageSubresourceLayers layers{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                        .layerCount = 1};
  const VkExtent2D size = gBuffers.getSize();
  const VkImageCopy region{.srcSubresource = layers,
                           .dstSubresource = layers,
                           .extent = {size.width, size.height, 1}};
  vkCmdCopyImage(cmd, gBuffers.getColorImage(RenderOutput::Linear),
                 VK_IMAGE_LAYOUT_GENERAL,
                 gBuffers.getColorImage(RenderOutput::Denoised),
                 VK_IMAGE_LAYOUT_GENERAL, 1, &region);

  addBarrier(VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
             VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
             VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT);
}

}  // namespace vkb
