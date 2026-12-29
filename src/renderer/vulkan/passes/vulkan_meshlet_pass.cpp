#include "vulkan_meshlet_pass.hpp"

#include <nvvk/debug_util.hpp>
#include <nvvk/default_structs.hpp>
#include <nvvk/gbuffers.hpp>

#include "_autogen/gltf_fragment.slang.h"
#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "renderer/vulkan/vulkan_meshlet_drawer.hpp"
#include "scene/resources/scene.hpp"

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
  m_fragmentShader =
      m_meshlets->createShader(VulkanSlangCompiler::instance().compile(
                                   "gltf_fragment.slang", gltf_fragment_slang),
                               VK_SHADER_STAGE_FRAGMENT_BIT, 0, "fragmentMain");
}

/**********************************************************/
void VulkanMeshletPass::deinit()
/**********************************************************/
{
  m_fragmentStatistics.deinit(m_context->getDevice());
  vkDestroyShaderEXT(m_context->getDevice(), m_fragmentShader, nullptr);
  m_fragmentShader = VK_NULL_HANDLE;
}

/**********************************************************/
void VulkanMeshletPass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.write(RenderOutput::Linear, PipelineStage::RenderTarget,
                ResourceState::RenderTarget);
  builder.write(RenderOutput::Normal, PipelineStage::RenderTarget,
                ResourceState::RenderTarget);
  builder.write(RenderOutput::Albedo, PipelineStage::RenderTarget,
                ResourceState::RenderTarget);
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
  const shaderio::SceneInfo& scene_info = vkCtx.sceneResources->sceneInfo;
  const VkExtent2D& size = gBuffers->getSize();

  NVVK_DBG_SCOPE(cmd);

  // Rendering to the GBuffer - Attachments
  VkRenderingAttachmentInfo colorAttachments[3] = {
      DEFAULT_VkRenderingAttachmentInfo, DEFAULT_VkRenderingAttachmentInfo,
      DEFAULT_VkRenderingAttachmentInfo};
  colorAttachments[0].loadOp = scene_info.light.useSky
                                   ? VK_ATTACHMENT_LOAD_OP_LOAD
                                   : VK_ATTACHMENT_LOAD_OP_CLEAR;
  colorAttachments[0].imageView =
      gBuffers->getColorImageView(RenderOutput::Linear);
  colorAttachments[0].clearValue = {
      .color = VkClearColorValue{scene_info.light.backgroundColor.x,
                                 scene_info.light.backgroundColor.y,
                                 scene_info.light.backgroundColor.z, 1.0f}};

  colorAttachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  colorAttachments[1].imageView =
      gBuffers->getColorImageView(RenderOutput::Normal);
  colorAttachments[1].clearValue = {.color = {0.0f, 0.0f, 0.0f, 0.0f}};

  colorAttachments[2].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  colorAttachments[2].imageView =
      gBuffers->getColorImageView(RenderOutput::Albedo);
  colorAttachments[2].clearValue = {.color = {0.0f, 0.0f, 0.0f, 0.0f}};

  VkRenderingAttachmentInfo depthAttachment = DEFAULT_VkRenderingAttachmentInfo;
  depthAttachment.imageView = gBuffers->getDepthImageView();
  depthAttachment.imageLayout =
      VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  // The depth pass has cleared it
  depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;

  VkRenderingInfo renderingInfo = DEFAULT_VkRenderingInfo;
  renderingInfo.renderArea = DEFAULT_VkRect2D(gBuffers->getSize());
  renderingInfo.colorAttachmentCount = 3;
  renderingInfo.pColorAttachments = colorAttachments;
  renderingInfo.pDepthAttachment = &depthAttachment;

  const bool measureFragments = m_fragmentStatistics.begin(
      vkCtx, m_context->getPhysicalDevice(), size, name().begin());

  m_meshlets->beginVisibleList(cmd);
  vkCmdBeginRendering(cmd, &renderingInfo);
  // Depth writes stay on: this also draws the meshlets that the depth pass
  // left out because they were hidden in the previous frame
  m_meshlets->drawAll(vkCtx, m_fragmentShader);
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
