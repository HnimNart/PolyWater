#include "vulkan_depth_prepass.hpp"

#include <nvvk/check_error.hpp>
#include <nvvk/default_structs.hpp>
#include <nvvk/gbuffers.hpp>
#include <nvvk/graphics_pipeline.hpp>

#include "_autogen/scene_depth.slang.h"
#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "renderer/vulkan/passes/raster_scene_draw.hpp"

namespace vkb
{

/**********************************************************/
void VulkanDepthPrepass::init()
/**********************************************************/
{
  const VkPushConstantRange range{.stageFlags = VK_SHADER_STAGE_ALL_GRAPHICS,
                                  .offset = 0,
                                  .size = sizeof(shaderio::PushConstant)};
  const VkPipelineLayoutCreateInfo layoutInfo{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &range};
  NVVK_CHECK(vkCreatePipelineLayout(m_context->getDevice(), &layoutInfo,
                                    nullptr, &m_layout));

  const auto code = VulkanSlangCompiler::instance().compile("scene_depth.slang",
                                                            scene_depth_slang);
  const VkShaderCreateInfoEXT shaderInfo{
      .sType = VK_STRUCTURE_TYPE_SHADER_CREATE_INFO_EXT,
      .stage = VK_SHADER_STAGE_VERTEX_BIT,
      .nextStage = VK_SHADER_STAGE_FRAGMENT_BIT,
      .codeType = VK_SHADER_CODE_TYPE_SPIRV_EXT,
      .codeSize = code.codeSize,
      .pCode = code.pCode,
      .pName = "vertexMain",
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &range};
  NVVK_CHECK(vkCreateShadersEXT(m_context->getDevice(), 1, &shaderInfo, nullptr,
                                &m_vertexShader));
}

/**********************************************************/
void VulkanDepthPrepass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.write(RenderOutput::DepthBuffer, PipelineStage::RenderTarget,
                ResourceState::DepthWrite);
}

/**********************************************************/
void VulkanDepthPrepass::execute(IRenderContext& ctx)
/**********************************************************/
{
  const auto& vkCtx = VulkanRenderContext::get(ctx);
  const VkCommandBuffer cmd = vkCtx.cmdBuffer;
#ifdef PROFILE_APP
  core::ProfilerTimeline::FrameSectionID section{};
  if (m_gpuTimer)
    section = m_gpuTimer->cmdFrameBeginSection(cmd, std::string(name()));
#endif
  const VkExtent2D size = vkCtx.gBuffers->getSize();
  VkRenderingAttachmentInfo depth = DEFAULT_VkRenderingAttachmentInfo;
  depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  depth.imageView = vkCtx.gBuffers->getDepthImageView();
  depth.clearValue.depthStencil = DEFAULT_VkClearDepthStencilValue;
  VkRenderingInfo rendering = DEFAULT_VkRenderingInfo;
  rendering.renderArea = DEFAULT_VkRect2D(size);
  rendering.pDepthAttachment = &depth;

  vkCmdBeginRendering(cmd, &rendering);
  nvvk::GraphicsPipelineState state{};
  state.rasterizationState.cullMode = VK_CULL_MODE_NONE;
  state.cmdApplyAllStates(cmd);
  state.cmdSetViewportAndScissor(cmd, size);
  vkCmdSetDepthTestEnable(cmd, VK_TRUE);
  vkCmdSetDepthWriteEnable(cmd, VK_TRUE);
  vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_LESS_OR_EQUAL);
  vkCmdSetPolygonModeEXT(cmd, vkCtx.pushValues.rasterParams.wireframe
                                  ? VK_POLYGON_MODE_LINE
                                  : VK_POLYGON_MODE_FILL);
  if (vkCtx.pushValues.rasterParams.wireframe)
    vkCmdSetLineWidth(cmd, vkCtx.pushValues.rasterParams.wireframeLineWidth);
  vkCmdSetVertexInputEXT(cmd, 0, nullptr, 0, nullptr);

  const VkShaderStageFlagBits stages[] = {
      VK_SHADER_STAGE_VERTEX_BIT,
      VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
      VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
      VK_SHADER_STAGE_GEOMETRY_BIT,
      VK_SHADER_STAGE_FRAGMENT_BIT,
      VK_SHADER_STAGE_TASK_BIT_EXT,
      VK_SHADER_STAGE_MESH_BIT_EXT};
  const VkShaderEXT shaders[] = {m_vertexShader, VK_NULL_HANDLE, VK_NULL_HANDLE,
                                 VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE,
                                 VK_NULL_HANDLE};
  vkCmdBindShadersEXT(cmd, 7, stages, shaders);
  drawRasterScene(cmd, m_layout, *vkCtx.sceneResources,
                  vkCtx.sceneInfo.viewProjMatrix, *m_assets, vkCtx.pushValues,
                  RasterInstances::eOpaque);
  vkCmdEndRendering(cmd);
#ifdef PROFILE_APP
  if (m_gpuTimer)
    m_gpuTimer->cmdFrameEndSection(cmd, section);
#endif
}

/**********************************************************/
void VulkanDepthPrepass::deinit()
/**********************************************************/
{
  vkDestroyShaderEXT(m_context->getDevice(), m_vertexShader, nullptr);
  vkDestroyPipelineLayout(m_context->getDevice(), m_layout, nullptr);
  m_vertexShader = VK_NULL_HANDLE;
  m_layout = VK_NULL_HANDLE;
}
}  // namespace vkb
