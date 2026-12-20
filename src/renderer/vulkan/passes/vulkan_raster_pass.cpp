#include "vulkan_raster_pass.hpp"

// Implementation Includes
#include <shaders/shared/structs.h>

#include <core/camera.hpp>
#include <nvvk/check_error.hpp>
#include <nvvk/debug_util.hpp>
#include <nvvk/default_structs.hpp>
#include <nvvk/gbuffers.hpp>
#include <nvvk/graphics_pipeline.hpp>

#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "core/frustum.hpp"
#include "core/timers.hpp"
#include "renderer/interfaces/renderer_interface.hpp"
#include "renderer/vulkan/vulkan_acceleration_structures.hpp"
#include "renderer/vulkan/vulkan_scene_asset_manager.hpp"

// Generated Shaders
#include "_autogen/gltf_fragment.slang.h"
#include "_autogen/gltf_raster.slang.h"

namespace vkb
{

/**********************************************************/
VulkanRasterPass::VulkanRasterPass(
    VulkanContextManager* contextManager, const nvvk::DescriptorPack& descPack,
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
  // Declare intention to write to the Linear, Normal, and Albedo color buffers
  builder.write(RenderOutput::Linear, PipelineStage::RenderTarget,
                ResourceState::RenderTarget);
  builder.write(RenderOutput::Normal, PipelineStage::RenderTarget,
                ResourceState::RenderTarget);
  builder.write(RenderOutput::Albedo, PipelineStage::RenderTarget,
                ResourceState::RenderTarget);

  // Declare intention to write to the Depth buffer
  builder.write(RenderOutput::DepthBuffer, PipelineStage::RenderTarget,
                ResourceState::DepthWrite);
}

/**********************************************************/
void VulkanRasterPass::resize(VkCommandBuffer /*cmd*/, VkExtent2D /*size*/)
/**********************************************************/
{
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
  const shaderio::SceneInfo& scene_info = sceneResources->sceneInfo;
  const VkExtent2D& size = gBuffers->getSize();
  const shaderio::RasterParams& rasterParams = constants.rasterParams;

  NVVK_DBG_SCOPE(cmd);

  // --- CULLING SETUP ---
  const glm::mat4& viewProj = scene_info.viewProjMatrix;
  core::Frustum cameraFrustum = core::extractFrustumPlanes(viewProj);
  uint32_t culledCount = 0;

  // Define push info
  const VkPushConstantsInfo pushInfo{
      .sType = VK_STRUCTURE_TYPE_PUSH_CONSTANTS_INFO,
      .layout = m_pipelineLayout,
      .stageFlags = VK_SHADER_STAGE_ALL_GRAPHICS,
      .offset = 0,
      .size = sizeof(shaderio::PushConstant),
      .pValues = &constants,
  };

  // Rendering to the GBuffer - Attachments
  VkRenderingAttachmentInfo colorAttachments[3] = {
      DEFAULT_VkRenderingAttachmentInfo, DEFAULT_VkRenderingAttachmentInfo,
      DEFAULT_VkRenderingAttachmentInfo};
  colorAttachments[0].loadOp = scene_info.light.useSky ? VK_ATTACHMENT_LOAD_OP_LOAD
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
  depthAttachment.clearValue = {.depthStencil =
                                    DEFAULT_VkClearDepthStencilValue};

  VkRenderingInfo renderingInfo = DEFAULT_VkRenderingInfo;
  renderingInfo.renderArea = DEFAULT_VkRect2D(gBuffers->getSize());
  renderingInfo.colorAttachmentCount = 3;
  renderingInfo.pColorAttachments = colorAttachments;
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
                 m_accel->tlas());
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

  const VkBool32 colorBlendEnables[3] = {VK_FALSE, VK_FALSE, VK_FALSE};
  vkCmdSetColorBlendEnableEXT(cmd, 0, 3, colorBlendEnables);
  const VkColorComponentFlags allRgba =
      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
      VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  const VkColorComponentFlags colorWriteMasks[3] = {allRgba, allRgba, allRgba};
  vkCmdSetColorWriteMaskEXT(cmd, 0, 3, colorWriteMasks);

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

  const VkShaderEXT shaders[] = {
      m_vertexShader,    // Maps to VERTEX
      VK_NULL_HANDLE,    // Maps to TESS_CONTROL (Disabled)
      VK_NULL_HANDLE,    // Maps to TESS_EVALUATION (Disabled)
      VK_NULL_HANDLE,    // Maps to GEOMETRY (Disabled)
      m_fragmentShader,  // Maps to FRAGMENT
      VK_NULL_HANDLE,    // Maps to TASK (Disabled)
      VK_NULL_HANDLE     // Maps to MESH (Disabled)
  };

  // 3. Bind all 7 explicitly
  vkCmdBindShadersEXT(cmd, 7, stages, shaders);

  // Vertex Input (Empty, pulled in shader)
  vkCmdSetVertexInputEXT(cmd, 0, nullptr, 0, nullptr);

  // Draw Loop
  for (size_t i = 0; i < sceneResources->instances.size(); i++)
  {

    const shaderio::Instance& instance = sceneResources->instances[i];
    uint32_t meshIndex = instance.meshIndex;
    const shaderio::MeshPrimitive& meshPrim = sceneResources->meshes[meshIndex];

    if (!core::isAABBInsideFrustum(cameraFrustum, meshPrim.bbox.min,
                                   meshPrim.bbox.max, instance.transform))
    {
      culledCount++;
      continue;  // Skip drawing this instance!
    }

    const shaderio::TriangleMesh& triMesh = meshPrim.triMesh;
    // Push constants
    constants.normalMatrix =
        glm::transpose(glm::inverse(glm::mat3(instance.transform)));
    constants.instanceIndex = int(i);
    vkCmdPushConstants2(cmd, &pushInfo);

    // Index Buffer
    const nvvk::Buffer& v = m_assetManager->getBufferFromIndex(meshIndex);
    vkCmdBindIndexBuffer(cmd, v.buffer, triMesh.indices.offset,
                         VkIndexType(meshPrim.indexType));

    // Draw
    vkCmdDrawIndexed(cmd, triMesh.indices.count, 1, 0, 0, 0);
  }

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
void VulkanRasterPass::reload()
/**********************************************************/
{
  clearShaders();
  compileShaders();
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
}

/**********************************************************/
void VulkanRasterPass::compileShaders()
/**********************************************************/
{
  SCOPED_TIMER_FUNC();

  VkShaderModuleCreateInfo vertexCode = VulkanSlangCompiler::instance().compile(
      "gltf_raster.slang", gltf_raster_slang);
  VkShaderModuleCreateInfo fragmentCode =
      VulkanSlangCompiler::instance().compile("gltf_fragment.slang",
                                              gltf_fragment_slang);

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
}

}  // namespace vkb
