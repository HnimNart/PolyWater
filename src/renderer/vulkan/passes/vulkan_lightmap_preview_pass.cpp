#include "vulkan_lightmap_preview_pass.hpp"

#include <nvvk/check_error.hpp>
#include <nvvk/default_structs.hpp>
#include <nvvk/gbuffers.hpp>
#include <nvvk/graphics_pipeline.hpp>

#include "_autogen/lightmap_preview.slang.h"
#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "renderer/vulkan/vulkan_scene_asset_manager.hpp"
#include "scene/resources/scene.hpp"
#include "shaders/shared/lightmap_preview.h"

namespace vkb
{
/**********************************************************/
VulkanLightmapPreviewPass::VulkanLightmapPreviewPass(
    VulkanContextManager* context, const VulkanSceneAssetManager* assets,
    const LightmapPreview* preview) :
    m_context(context), m_assets(assets), m_preview(preview)
/**********************************************************/
{
}

/**********************************************************/
void VulkanLightmapPreviewPass::init()
/**********************************************************/
{
  const VkPushConstantRange range{.stageFlags = VK_SHADER_STAGE_ALL_GRAPHICS,
                                  .offset = 0,
                                  .size =
                                      sizeof(shaderio::LightmapPreviewPush)};
  const VkPipelineLayoutCreateInfo layoutInfo{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &range};
  NVVK_CHECK(vkCreatePipelineLayout(m_context->getDevice(), &layoutInfo,
                                    nullptr, &m_layout));
  auto code = VulkanSlangCompiler::instance().compile("lightmap_preview.slang",
                                                      lightmap_preview_slang);
  VkShaderCreateInfoEXT shaderInfo{.sType =
                                       VK_STRUCTURE_TYPE_SHADER_CREATE_INFO_EXT,
                                   .codeType = VK_SHADER_CODE_TYPE_SPIRV_EXT,
                                   .codeSize = code.codeSize,
                                   .pCode = code.pCode,
                                   .pushConstantRangeCount = 1,
                                   .pPushConstantRanges = &range};
  shaderInfo.stage = VK_SHADER_STAGE_VERTEX_BIT;
  shaderInfo.nextStage = VK_SHADER_STAGE_FRAGMENT_BIT;
  shaderInfo.pName = "vertexMain";
  NVVK_CHECK(vkCreateShadersEXT(m_context->getDevice(), 1, &shaderInfo, nullptr,
                                &m_vertexShader));
  shaderInfo.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  shaderInfo.nextStage = 0;
  shaderInfo.pName = "fragmentMain";
  NVVK_CHECK(vkCreateShadersEXT(m_context->getDevice(), 1, &shaderInfo, nullptr,
                                &m_fragmentShader));
}

/**********************************************************/
void VulkanLightmapPreviewPass::deinit()
/**********************************************************/
{
  vkDestroyShaderEXT(m_context->getDevice(), m_vertexShader, nullptr);
  vkDestroyShaderEXT(m_context->getDevice(), m_fragmentShader, nullptr);
  vkDestroyPipelineLayout(m_context->getDevice(), m_layout, nullptr);
}

/**********************************************************/
void VulkanLightmapPreviewPass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.write(RenderOutput::Denoised, PipelineStage::RenderTarget,
                ResourceState::RenderTarget);
  builder.read(RenderOutput::DepthBuffer, PipelineStage::RenderTarget,
               ResourceState::DepthRead);
}

/**********************************************************/
void VulkanLightmapPreviewPass::execute(IRenderContext& ctx)
/**********************************************************/
{
  const auto& vkCtx = VulkanRenderContext::get(ctx);
  if (!vkCtx.pushValues.rasterParams.lightmapTexelGrid ||
      m_preview->meshes.empty())
    return;

  const auto* scene = vkCtx.sceneResources;
  const auto* gBuffers = vkCtx.gBuffers;
  VkCommandBuffer cmd = vkCtx.cmdBuffer;
  VkRenderingAttachmentInfo color = DEFAULT_VkRenderingAttachmentInfo;
  color.imageView = gBuffers->getColorImageView(RenderOutput::Denoised);
  color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  VkRenderingAttachmentInfo depth = DEFAULT_VkRenderingAttachmentInfo;
  depth.imageView = gBuffers->getDepthImageView();
  depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
  depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  depth.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
  VkRenderingInfo rendering = DEFAULT_VkRenderingInfo;
  rendering.renderArea = DEFAULT_VkRect2D(gBuffers->getSize());
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachments = &color;
  rendering.pDepthAttachment = &depth;
  vkCmdBeginRendering(cmd, &rendering);

  nvvk::GraphicsPipelineState state{};
  state.rasterizationState.cullMode = VK_CULL_MODE_NONE;
  state.cmdApplyAllStates(cmd);
  state.cmdSetViewportAndScissor(cmd, gBuffers->getSize());
  vkCmdSetDepthTestEnable(cmd, VK_TRUE);
  vkCmdSetDepthWriteEnable(cmd, VK_FALSE);
  vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_LESS_OR_EQUAL);
  vkCmdSetDepthBiasEnable(cmd, VK_TRUE);
  vkCmdSetDepthBias(cmd, -1.0f, 0.0f, -1.0f);
  vkCmdSetPolygonModeEXT(cmd, VK_POLYGON_MODE_FILL);
  const VkBool32 blend = VK_TRUE;
  vkCmdSetColorBlendEnableEXT(cmd, 0, 1, &blend);
  const VkColorBlendEquationEXT equation{
      .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
      .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
      .colorBlendOp = VK_BLEND_OP_ADD,
      .srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
      .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
      .alphaBlendOp = VK_BLEND_OP_ADD};
  vkCmdSetColorBlendEquationEXT(cmd, 0, 1, &equation);
  const VkColorComponentFlags mask = VK_COLOR_COMPONENT_R_BIT |
                                     VK_COLOR_COMPONENT_G_BIT |
                                     VK_COLOR_COMPONENT_B_BIT;
  vkCmdSetColorWriteMaskEXT(cmd, 0, 1, &mask);
  const VkShaderStageFlagBits stages[] = {
      VK_SHADER_STAGE_VERTEX_BIT,
      VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
      VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
      VK_SHADER_STAGE_GEOMETRY_BIT,
      VK_SHADER_STAGE_FRAGMENT_BIT,
      VK_SHADER_STAGE_TASK_BIT_EXT,
      VK_SHADER_STAGE_MESH_BIT_EXT};
  const VkShaderEXT shaders[] = {
      m_vertexShader,   VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE,
      m_fragmentShader, VK_NULL_HANDLE, VK_NULL_HANDLE};
  vkCmdBindShadersEXT(cmd, 7, stages, shaders);
  vkCmdSetVertexInputEXT(cmd, 0, nullptr, 0, nullptr);

  for (const auto& instance : scene->instances)
  {
    if (instance.hit_group != MaterialType::eDiffuse &&
        instance.hit_group != MaterialType::eGltfPbr)
      continue;
    const auto it = m_preview->meshes.find(instance.meshIndex);
    if (it == m_preview->meshes.end())
      continue;
    const auto& preview = it->second;
    const auto& mesh = preview.primitive.triMesh;
    shaderio::LightmapPreviewPush push{};
    push.mvp = scene->sceneInfo.viewProjMatrix * instance.transform;
    push.buffer.address = preview.buffer.address;
    push.positionOffset = mesh.positions.offset;
    push.positionStride = mesh.positions.byteStride;
    push.uvOffset = mesh.lightmapUvs.offset;
    push.uvStride = mesh.lightmapUvs.byteStride;
    push.atlasWidth = preview.width;
    push.atlasHeight = preview.height;
    push.color = m_preview->color;
    vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_ALL_GRAPHICS, 0,
                       sizeof(push), &push);
    const auto& buffer = m_assets->deviceResources().bDatas[preview.buffer.id];
    vkCmdBindIndexBuffer(cmd, buffer.buffer, mesh.indices.offset,
                         VkIndexType(preview.primitive.indexType));
    vkCmdDrawIndexed(cmd, mesh.indices.count, 1, 0, 0, 0);
  }
  vkCmdEndRendering(cmd);
}
}  // namespace vkb
