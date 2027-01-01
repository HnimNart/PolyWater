#include "vulkan_meshlet_pass.hpp"

#include <nvvk/debug_util.hpp>
#include <nvvk/default_structs.hpp>
#include <nvvk/gbuffers.hpp>

#include "_autogen/scene_fragment.slang.h"
#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "renderer/vulkan/passes/raster_targets.hpp"
#include "renderer/vulkan/vulkan_meshlet_drawer.hpp"

namespace vkb
{

/**********************************************************/
VulkanMeshletPass::VulkanMeshletPass(
    VulkanContextManager* context,
    std::shared_ptr<const VulkanMeshletDrawer> meshlets) :
    m_context(context), m_meshlets(std::move(meshlets))
/**********************************************************/
{
}

/**********************************************************/
void VulkanMeshletPass::init()
/**********************************************************/
{
  const VkShaderModuleCreateInfo code = VulkanSlangCompiler::instance().compile(
      "scene_fragment.slang", scene_fragment_slang);
  m_fragmentShader = m_meshlets->createShader(
      code, VK_SHADER_STAGE_FRAGMENT_BIT, 0, "fragmentMain");
  m_splitFragmentShader = m_meshlets->createShader(
      code, VK_SHADER_STAGE_FRAGMENT_BIT, 0, "fragmentMainSplit");
  m_cutoutShader = m_meshlets->createShader(code, VK_SHADER_STAGE_FRAGMENT_BIT,
                                            0, "fragmentCutout");
  m_splitCutoutShader = m_meshlets->createShader(
      code, VK_SHADER_STAGE_FRAGMENT_BIT, 0, "fragmentCutoutSplit");
}

/**********************************************************/
void VulkanMeshletPass::deinit()
/**********************************************************/
{
  m_fragmentStatistics.deinit(m_context->getDevice());
  vkDestroyShaderEXT(m_context->getDevice(), m_fragmentShader, nullptr);
  vkDestroyShaderEXT(m_context->getDevice(), m_splitFragmentShader, nullptr);
  vkDestroyShaderEXT(m_context->getDevice(), m_cutoutShader, nullptr);
  vkDestroyShaderEXT(m_context->getDevice(), m_splitCutoutShader, nullptr);
  m_fragmentShader = VK_NULL_HANDLE;
  m_splitFragmentShader = VK_NULL_HANDLE;
  m_cutoutShader = VK_NULL_HANDLE;
  m_splitCutoutShader = VK_NULL_HANDLE;
}

/**********************************************************/
void VulkanMeshletPass::setup(PassBuilder& builder)
/**********************************************************/
{
  declareRasterTargets(builder);
  builder.write(RenderOutput::DepthBuffer, PipelineStage::RenderTarget,
                ResourceState::DepthWrite);
}

/**********************************************************/
void VulkanMeshletPass::execute(IRenderContext& ctx)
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
  const nvvk::GBuffer* gBuffers = vkCtx.gBuffers;
  const VkExtent2D& size = gBuffers->getSize();

  NVVK_DBG_SCOPE(cmd);

  // Rendering to the GBuffer - Attachments
  const RasterTargets targets = rasterTargets(vkCtx);

  VkRenderingAttachmentInfo depthAttachment = DEFAULT_VkRenderingAttachmentInfo;
  depthAttachment.imageView = gBuffers->getDepthImageView();
  depthAttachment.imageLayout =
      VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  // The depth pass has cleared it
  depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;

  VkRenderingInfo renderingInfo = DEFAULT_VkRenderingInfo;
  renderingInfo.renderArea = DEFAULT_VkRect2D(gBuffers->getSize());
  renderingInfo.colorAttachmentCount = targets.count;
  renderingInfo.pColorAttachments = targets.attachments.data();
  renderingInfo.pDepthAttachment = &depthAttachment;

  const bool measureFragments = m_fragmentStatistics.begin(
      vkCtx, m_context->getPhysicalDevice(), size, name().begin());

  const VkShaderEXT fragmentShader =
      vkCtx.features.splitLighting ? m_splitFragmentShader : m_fragmentShader;
  const VkShaderEXT cutoutShader =
      vkCtx.features.splitLighting ? m_splitCutoutShader : m_cutoutShader;
  m_meshlets->beginVisibleList(cmd);
  vkCmdBeginRendering(cmd, &renderingInfo);
  // Depth writes stay on: this also draws the meshlets that the depth pass
  // left out because they were hidden in the previous frame
  m_meshlets->drawAll(vkCtx, fragmentShader, cutoutShader);
  vkCmdEndRendering(cmd);
  m_meshlets->endVisibleList(cmd);
  if (measureFragments)
    m_fragmentStatistics.end(vkCtx);

#ifdef PROFILE_APP
  if (_profActive)
    m_gpuTimer->cmdFrameEndSection(cmd, _profId);
#endif
}

}  // namespace vkb
