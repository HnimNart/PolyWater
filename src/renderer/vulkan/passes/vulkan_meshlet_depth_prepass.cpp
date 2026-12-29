#include "vulkan_meshlet_depth_prepass.hpp"

#include <nvvk/default_structs.hpp>
#include <nvvk/gbuffers.hpp>

#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "renderer/vulkan/vulkan_meshlet_drawer.hpp"

namespace vkb
{

/**********************************************************/
void VulkanMeshletDepthPrepass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.write(RenderOutput::DepthBuffer, PipelineStage::RenderTarget,
                ResourceState::DepthWrite);
}

/**********************************************************/
void VulkanMeshletDepthPrepass::execute(IRenderContext& ctx)
/**********************************************************/
{
  const auto& vkCtx = VulkanRenderContext::get(ctx);
#ifdef PROFILE_APP
  core::ProfilerTimeline::FrameSectionID section{};
  if (m_gpuTimer)
    section =
        m_gpuTimer->cmdFrameBeginSection(vkCtx.cmdBuffer, std::string(name()));
#endif
  VkRenderingAttachmentInfo depth = DEFAULT_VkRenderingAttachmentInfo;
  depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  depth.imageView = vkCtx.gBuffers->getDepthImageView();
  depth.clearValue.depthStencil = DEFAULT_VkClearDepthStencilValue;
  VkRenderingInfo rendering = DEFAULT_VkRenderingInfo;
  rendering.renderArea = DEFAULT_VkRect2D(vkCtx.gBuffers->getSize());
  rendering.pDepthAttachment = &depth;

  vkCmdBeginRendering(vkCtx.cmdBuffer, &rendering);
  if (vkCtx.pushValues.rasterParams.depthPrepassEnabled)
  {
    m_meshlets->drawPreviouslyVisible(vkCtx);
  }
  vkCmdEndRendering(vkCtx.cmdBuffer);

#ifdef PROFILE_APP
  if (m_gpuTimer)
    m_gpuTimer->cmdFrameEndSection(vkCtx.cmdBuffer, section);
#endif
}

}  // namespace vkb
