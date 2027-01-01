#include "vulkan_raster_pass.hpp"

// Implementation Includes
#include <shaders/shared/structs.h>

#include <nvvk/check_error.hpp>
#include <nvvk/debug_util.hpp>
#include <nvvk/default_structs.hpp>
#include <nvvk/gbuffers.hpp>
#include <nvvk/graphics_pipeline.hpp>

#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "core/timers.hpp"
#include "renderer/vulkan/passes/raster_scene_draw.hpp"
#include "renderer/vulkan/passes/raster_targets.hpp"
#include "renderer/vulkan/vulkan_acceleration_structures.hpp"
#include "renderer/vulkan/vulkan_scene_asset_manager.hpp"

// Generated Shaders
#include "_autogen/scene_fragment.slang.h"
#include "_autogen/scene_vertex.slang.h"

namespace vkb
{

/**********************************************************/
VulkanRasterPass::VulkanRasterPass(VulkanContextManager* contextManager,
                                   const nvvk::DescriptorPack& descPack,
                                   const VulkanSceneAssetManager* assetManager,
                                   const VulkanAccelerationStructures* accel) :
    m_context_manager(contextManager), m_assetManager(assetManager),
    m_accel(accel), m_descPack(descPack)
/**********************************************************/
{
}

/**********************************************************/
void VulkanRasterPass::init()
/**********************************************************/
{
  nvvk::DescriptorBindings passBindings;
  passBindings.addBinding(
      {.binding = shaderio::BindRaster::eRasterTlas,
       .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
       .descriptorCount = 1,
       .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT});

  m_passDescPack.init(passBindings, m_context_manager->getDevice(), 0,
                      VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR);

  createPipelineLayout(m_context_manager->getDevice());
  compileShaders();
}

/**********************************************************/
void VulkanRasterPass::deinit()
/**********************************************************/
{
  m_fragmentStatistics.deinit(m_context_manager->getDevice());
  vkDestroyPipelineLayout(m_context_manager->getDevice(), m_pipelineLayout,
                          nullptr);
  clearShaders();
  m_passDescPack.deinit();
}

/**********************************************************/
void VulkanRasterPass::setup(PassBuilder& builder)
/**********************************************************/
{
  declareRasterTargets(builder);

  // Declare intention to write to the Depth buffer
  builder.write(RenderOutput::DepthBuffer, PipelineStage::RenderTarget,
                ResourceState::DepthWrite);
}

/**********************************************************/
void VulkanRasterPass::execute(IRenderContext& ctx)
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

  shaderio::PushConstant constants = vkCtx.pushValues;
  const scene::Scene* sceneResources = vkCtx.sceneResources;
  const VkExtent2D& size = gBuffers->getSize();
  const shaderio::RasterParams& rasterParams = constants.rasterParams;

  NVVK_DBG_SCOPE(cmd);

  // Rendering to the GBuffer - Attachments
  const RasterTargets targets = rasterTargets(vkCtx);

  VkRenderingAttachmentInfo depthAttachment = DEFAULT_VkRenderingAttachmentInfo;
  depthAttachment.imageView = gBuffers->getDepthImageView();
  depthAttachment.imageLayout =
      VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  if (vkCtx.features.depthPrepass)
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  depthAttachment.clearValue = {.depthStencil =
                                    DEFAULT_VkClearDepthStencilValue};

  VkRenderingInfo renderingInfo = DEFAULT_VkRenderingInfo;
  renderingInfo.renderArea = DEFAULT_VkRect2D(gBuffers->getSize());
  renderingInfo.colorAttachmentCount = targets.count;
  renderingInfo.pColorAttachments = targets.attachments.data();
  renderingInfo.pDepthAttachment = &depthAttachment;

  // Bind Descriptor Sets
  const VkBindDescriptorSetsInfo bindDescriptorSetsInfo{
      .sType = VK_STRUCTURE_TYPE_BIND_DESCRIPTOR_SETS_INFO,
      .stageFlags = VK_SHADER_STAGE_ALL_GRAPHICS,
      .layout = m_pipelineLayout,
      .firstSet = 0,
      .descriptorSetCount = 1,
      .pDescriptorSets = m_descPack.getSetPtr()};
  vkCmdBindDescriptorSets2(cmd, &bindDescriptorSetsInfo);

  if (m_accel && m_accel->tlas().accel != VK_NULL_HANDLE)
  {
    nvvk::WriteSetContainer write{};
    write.append(m_passDescPack.makeWrite(shaderio::BindRaster::eRasterTlas),
                 m_accel->shadowTlas());
    vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              m_pipelineLayout, 1, write.size(), write.data());
  }

  const bool measureFragments = m_fragmentStatistics.begin(
      vkCtx, m_context_manager->getPhysicalDevice(), size, name().begin());

  // ** BEGIN RENDERING **
  vkCmdBeginRendering(cmd, &renderingInfo);

  nvvk::GraphicsPipelineState pipelineState{};
  pipelineState.rasterizationState.cullMode = VK_CULL_MODE_NONE;
  pipelineState.cmdApplyAllStates(cmd);
  pipelineState.cmdSetViewportAndScissor(cmd, size);

  cmdSetRasterTargetState(cmd);

  // --- Dynamic State Setups ---
  vkCmdSetDepthTestEnable(cmd, VK_TRUE);
  vkCmdSetDepthWriteEnable(cmd, VK_TRUE);
  vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_LESS_OR_EQUAL);

  // Wireframe Toggle Logic
  VkPolygonMode polyMode =
      rasterParams.wireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
  vkCmdSetPolygonModeEXT(cmd, polyMode);

  if (rasterParams.wireframe)
  {
    vkCmdSetLineWidth(cmd, rasterParams.wireframeLineWidth);
  }

  // Define all 7 possible graphics stages
  const VkShaderStageFlagBits stages[] = {
      VK_SHADER_STAGE_VERTEX_BIT,
      VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
      VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
      VK_SHADER_STAGE_GEOMETRY_BIT,
      VK_SHADER_STAGE_FRAGMENT_BIT,
      VK_SHADER_STAGE_TASK_BIT_EXT,
      VK_SHADER_STAGE_MESH_BIT_EXT};

  const VkShaderEXT fragmentShader =
      vkCtx.features.splitLighting ? m_splitFragmentShader : m_fragmentShader;
  const VkShaderEXT cutoutShader =
      vkCtx.features.splitLighting ? m_splitCutoutShader : m_cutoutShader;
  const VkShaderEXT shaders[] = {
      m_vertexShader,  // Maps to VERTEX
      VK_NULL_HANDLE,  // Maps to TESS_CONTROL (Disabled)
      VK_NULL_HANDLE,  // Maps to TESS_EVALUATION (Disabled)
      VK_NULL_HANDLE,  // Maps to GEOMETRY (Disabled)
      fragmentShader,  // Maps to FRAGMENT
      VK_NULL_HANDLE,  // Maps to TASK (Disabled)
      VK_NULL_HANDLE   // Maps to MESH (Disabled)
  };

  // Vertex input is pulled from buffers in the vertex shader.
  vkCmdSetVertexInputEXT(cmd, 0, nullptr, 0, nullptr);

  vkCmdBindShadersEXT(cmd, 7, stages, shaders);
  const auto draw = [&](RasterInstances drawn)
  {
    const VkShaderStageFlagBits stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    vkCmdBindShadersEXT(cmd, 1, &stage,
                        drawn == RasterInstances::eCutout ? &cutoutShader
                                                          : &fragmentShader);
    return drawRasterScene(cmd, m_pipelineLayout, *sceneResources,
                           vkCtx.sceneInfo.viewProjMatrix, *m_assetManager,
                           constants, drawn);
  };
  uint32_t culledCount = 0;
  // Cutouts come first, so that what they cover is not shaded. The prepass left
  // them out.
  if (sceneResources->hasCutout())
  {
    culledCount += draw(RasterInstances::eCutout);
  }
  if (vkCtx.features.depthPrepass)
  {
    vkCmdSetDepthWriteEnable(cmd, VK_FALSE);
    vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_EQUAL);
  }
  culledCount += draw(RasterInstances::eOpaque);
  if (culledCount > 0)
  {
    LOGD("Rasterizer: Culled %u / %zu instances", culledCount,
         sceneResources->instances.size());
  }

  // ** END RENDERING **
  vkCmdEndRendering(cmd);
  if (measureFragments)
    m_fragmentStatistics.end(vkCtx);

#ifdef PROFILE_APP
  if (_profActive)
    m_gpuTimer->cmdFrameEndSection(cmd, _profId);
#endif
}

/**********************************************************/
void VulkanRasterPass::createPipelineLayout(VkDevice device)
/**********************************************************/
{
  const VkPushConstantRange pushConstantRange{
      .stageFlags = VK_SHADER_STAGE_ALL_GRAPHICS,
      .offset = 0,
      .size = sizeof(shaderio::PushConstant)};

  VkDescriptorSetLayout layouts[] = {m_descPack.getLayout(),
                                     m_passDescPack.getLayout()};

  const VkPipelineLayoutCreateInfo pipelineLayoutInfo{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 2,
      .pSetLayouts = layouts,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &pushConstantRange,
  };
  NVVK_CHECK(vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr,
                                    &m_pipelineLayout));
  NVVK_DBG_NAME(m_pipelineLayout);
}

/**********************************************************/
void VulkanRasterPass::clearShaders()
/**********************************************************/
{
  vkDestroyShaderEXT(m_context_manager->getDevice(), m_vertexShader, nullptr);
  vkDestroyShaderEXT(m_context_manager->getDevice(), m_fragmentShader, nullptr);
  vkDestroyShaderEXT(m_context_manager->getDevice(), m_splitFragmentShader,
                     nullptr);
  vkDestroyShaderEXT(m_context_manager->getDevice(), m_cutoutShader, nullptr);
  vkDestroyShaderEXT(m_context_manager->getDevice(), m_splitCutoutShader,
                     nullptr);
}

/**********************************************************/
void VulkanRasterPass::compileShaders()
/**********************************************************/
{
  SCOPED_TIMER_FUNC();

  VkShaderModuleCreateInfo vertexCode = VulkanSlangCompiler::instance().compile(
      "scene_vertex.slang", scene_vertex_slang);
  VkShaderModuleCreateInfo fragmentCode =
      VulkanSlangCompiler::instance().compile("scene_fragment.slang",
                                              scene_fragment_slang);

  const VkPushConstantRange pushConstantRange{
      .stageFlags = VK_SHADER_STAGE_ALL_GRAPHICS,
      .offset = 0,
      .size = sizeof(shaderio::PushConstant),
  };

  VkDescriptorSetLayout layouts[] = {m_descPack.getLayout(),
                                     m_passDescPack.getLayout()};

  VkShaderCreateInfoEXT shaderInfo{
      .sType = VK_STRUCTURE_TYPE_SHADER_CREATE_INFO_EXT,
      .codeType = VK_SHADER_CODE_TYPE_SPIRV_EXT,
      .pName = "main",
      .setLayoutCount = 2,
      .pSetLayouts = layouts,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &pushConstantRange,
  };

  // Vertex Shader
  shaderInfo.stage = VK_SHADER_STAGE_VERTEX_BIT;
  shaderInfo.nextStage = VK_SHADER_STAGE_FRAGMENT_BIT;
  shaderInfo.pName = "vertexMain";
  shaderInfo.codeSize = vertexCode.codeSize;
  shaderInfo.pCode = vertexCode.pCode;
  vkCreateShadersEXT(m_context_manager->getDevice(), 1U, &shaderInfo, nullptr,
                     &m_vertexShader);
  NVVK_DBG_NAME(m_vertexShader);

  // Fragment Shader
  shaderInfo.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  shaderInfo.nextStage = 0;
  shaderInfo.pName = "fragmentMain";
  shaderInfo.codeSize = fragmentCode.codeSize;
  shaderInfo.pCode = fragmentCode.pCode;
  vkCreateShadersEXT(m_context_manager->getDevice(), 1U, &shaderInfo, nullptr,
                     &m_fragmentShader);
  NVVK_DBG_NAME(m_fragmentShader);

  shaderInfo.pName = "fragmentMainSplit";
  vkCreateShadersEXT(m_context_manager->getDevice(), 1U, &shaderInfo, nullptr,
                     &m_splitFragmentShader);
  NVVK_DBG_NAME(m_splitFragmentShader);

  shaderInfo.pName = "fragmentCutout";
  vkCreateShadersEXT(m_context_manager->getDevice(), 1U, &shaderInfo, nullptr,
                     &m_cutoutShader);
  NVVK_DBG_NAME(m_cutoutShader);

  shaderInfo.pName = "fragmentCutoutSplit";
  vkCreateShadersEXT(m_context_manager->getDevice(), 1U, &shaderInfo, nullptr,
                     &m_splitCutoutShader);
  NVVK_DBG_NAME(m_splitCutoutShader);
}

}  // namespace vkb
