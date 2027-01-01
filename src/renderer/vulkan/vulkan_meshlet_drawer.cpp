#include "vulkan_meshlet_drawer.hpp"

#include <nvvk/barriers.hpp>
#include <nvvk/check_error.hpp>
#include <nvvk/compute_pipeline.hpp>
#include <nvvk/debug_util.hpp>
#include <nvvk/gbuffers.hpp>
#include <nvvk/graphics_pipeline.hpp>
#include <nvvk/specialization.hpp>

#include "_autogen/meshlet_mesh.slang.h"
#include "_autogen/meshlet_task.slang.h"
#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "core/timers.hpp"
#include "renderer/vulkan/passes/raster_targets.hpp"
#include "renderer/vulkan/vulkan_acceleration_structures.hpp"
#include "renderer/vulkan/vulkan_scene_asset_manager.hpp"
#include "scene/resources/scene.hpp"
#include "shaders/shared/bindings.h"

namespace vkb
{

namespace
{
constexpr VkPushConstantRange kPushConstants{
    .stageFlags = VK_SHADER_STAGE_TASK_BIT_EXT | VK_SHADER_STAGE_MESH_BIT_EXT |
                  VK_SHADER_STAGE_FRAGMENT_BIT,
    .offset = 0,
    .size = sizeof(shaderio::PushConstant)};
}  // namespace

/**********************************************************/
VulkanMeshletDrawer::VulkanMeshletDrawer(
    VulkanContextManager* context, const VulkanSceneAssetManager* assets,
    const nvvk::Image* hiZTexture, const VulkanAccelerationStructures* accel) :
    m_context(context), m_assets(assets), m_hiZTexture(hiZTexture),
    m_accel(accel)
/**********************************************************/
{
  nvvk::DescriptorBindings passBindings;
  passBindings.addBinding({.binding = shaderio::BindRaster::eHiZTexture,
                           .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                           .descriptorCount = 1,
                           .stageFlags = VK_SHADER_STAGE_TASK_BIT_EXT});

  passBindings.addBinding(
      {.binding = shaderio::BindRaster::eRasterTlas,
       .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
       .descriptorCount = 1,
       .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT});

  m_passDescPack.init(passBindings, m_context->getDevice(), 0,
                      VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR);

  createPipelineLayout();
  createShaders();
}

/**********************************************************/
VulkanMeshletDrawer::~VulkanMeshletDrawer()
/**********************************************************/
{
  const VkDevice device = m_context->getDevice();
  vkDestroyShaderEXT(device, m_taskShader, nullptr);
  vkDestroyShaderEXT(device, m_cutoutTaskShader, nullptr);
  vkDestroyShaderEXT(device, m_visibleTaskShader, nullptr);
  vkDestroyShaderEXT(device, m_meshShader, nullptr);
  vkDestroyPipelineLayout(device, m_pipelineLayout, nullptr);
  m_passDescPack.deinit();
}

/**********************************************************/
void VulkanMeshletDrawer::drawPreviouslyVisible(
    const VulkanRenderContext& ctx) const
/**********************************************************/
{
  const VulkanSceneGpuData& sceneData = m_assets->deviceResources();
  if (sceneData.meshletRefCount == 0)
  {
    return;
  }
  bindState(ctx, m_visibleTaskShader, VK_NULL_HANDLE);
  vkCmdDrawMeshTasksIndirectEXT(ctx.cmdBuffer,
                                sceneData.bVisibleMeshlets.buffer, 0, 1,
                                sizeof(VkDrawMeshTasksIndirectCommandEXT));
}

/**********************************************************/
void VulkanMeshletDrawer::drawAll(const VulkanRenderContext& ctx,
                                  VkShaderEXT fragmentShader,
                                  VkShaderEXT cutoutShader) const
/**********************************************************/
{
  const VulkanSceneGpuData& sceneData = m_assets->deviceResources();
  if (sceneData.meshletRefCount == 0)
  {
    return;
  }
  const uint32_t taskGroupCount = nvvk::getGroupCounts(
      sceneData.meshletRefCount, m_context->getWorkgroupSizes().task);
  // Cutouts come first, so that what they cover is not shaded
  if (ctx.sceneResources->hasCutout())
  {
    bindState(ctx, m_cutoutTaskShader, cutoutShader);
    vkCmdDrawMeshTasksEXT(ctx.cmdBuffer, taskGroupCount, 1, 1);
  }
  bindState(ctx, m_taskShader, fragmentShader);
  vkCmdDrawMeshTasksEXT(ctx.cmdBuffer, taskGroupCount, 1, 1);
}

/**********************************************************/
void VulkanMeshletDrawer::beginVisibleList(VkCommandBuffer cmd) const
/**********************************************************/
{
  const VulkanSceneGpuData& sceneData = m_assets->deviceResources();
  if (sceneData.meshletRefCount == 0)
  {
    return;
  }
  // The depth pass has to finish reading the previous list
  nvvk::cmdMemoryBarrier(cmd,
                         VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT |
                             VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_NONE,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT);
  const shaderio::VisibleMeshlets empty{0, 1, 1, 0};
  vkCmdUpdateBuffer(cmd, sceneData.bVisibleMeshlets.buffer, 0, sizeof(empty),
                    &empty);
  nvvk::cmdMemoryBarrier(
      cmd, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
      VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
      VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT);
}

/**********************************************************/
void VulkanMeshletDrawer::endVisibleList(VkCommandBuffer cmd) const
/**********************************************************/
{
  nvvk::cmdMemoryBarrier(cmd, VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT,
                         VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT |
                             VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT,
                         VK_ACCESS_2_SHADER_WRITE_BIT,
                         VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT |
                             VK_ACCESS_2_SHADER_READ_BIT);
}

/**********************************************************/
void VulkanMeshletDrawer::bindState(const VulkanRenderContext& ctx,
                                    VkShaderEXT taskShader,
                                    VkShaderEXT fragmentShader) const
/**********************************************************/
{
  const VkCommandBuffer cmd = ctx.cmdBuffer;
  const VkExtent2D& size = ctx.gBuffers->getSize();
  shaderio::PushConstant constants = ctx.pushValues;
  const shaderio::RasterParams& rasterParams = constants.rasterParams;

  // --- BIND SET 0 (Global Textures) ---
  const VkBindDescriptorSetsInfo bindDescriptorSetsInfo{
      .sType = VK_STRUCTURE_TYPE_BIND_DESCRIPTOR_SETS_INFO,
      .stageFlags = kPushConstants.stageFlags,
      .layout = m_pipelineLayout,
      .firstSet = 0,
      .descriptorSetCount = 1,
      .pDescriptorSets = m_assets->getDesriptorPack().getSetPtr()};
  vkCmdBindDescriptorSets2(cmd, &bindDescriptorSetsInfo);

  // --- PUSH SET 1 (Hi-Z Pass Data & TLAS) ---
  {
    nvvk::WriteSetContainer write{};
    VkDescriptorImageInfo hizTexInfo{};

    if (m_hiZTexture && m_hiZTexture->image != VK_NULL_HANDLE)
    {
      hizTexInfo = {VK_NULL_HANDLE, m_hiZTexture->descriptor.imageView,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
      write.append(m_passDescPack.makeWrite(shaderio::BindRaster::eHiZTexture),
                   &hizTexInfo);
    }

    if (m_accel && m_accel->tlas().accel != VK_NULL_HANDLE)
    {
      write.append(m_passDescPack.makeWrite(shaderio::BindRaster::eRasterTlas),
                   m_accel->shadowTlas());
    }

    if (write.size() > 0)
    {
      vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                m_pipelineLayout, 1, write.size(),
                                write.data());
    }
  }

  nvvk::GraphicsPipelineState pipelineState{};
  pipelineState.rasterizationState.cullMode = VK_CULL_MODE_NONE;
  pipelineState.cmdApplyAllStates(cmd);
  pipelineState.cmdSetViewportAndScissor(cmd, size);

  cmdSetRasterTargetState(cmd);

  // --- Dynamic State Setups ---
  vkCmdSetCullMode(cmd, VK_CULL_MODE_NONE);
  vkCmdSetFrontFace(cmd, VK_FRONT_FACE_COUNTER_CLOCKWISE);
  vkCmdSetDepthTestEnable(cmd, VK_TRUE);
  vkCmdSetDepthWriteEnable(cmd, VK_TRUE);
  vkCmdSetDepthCompareOp(cmd, VK_COMPARE_OP_LESS_OR_EQUAL);

  VkPolygonMode polyMode =
      rasterParams.wireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
  vkCmdSetPolygonModeEXT(cmd, polyMode);
  if (rasterParams.wireframe)
  {
    vkCmdSetLineWidth(cmd, rasterParams.wireframeLineWidth);
  }

  // --- BIND MESH & FRAGMENT SHADERS ---
  const VkShaderStageFlagBits stages[] = {
      VK_SHADER_STAGE_VERTEX_BIT,
      VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
      VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
      VK_SHADER_STAGE_GEOMETRY_BIT,
      VK_SHADER_STAGE_FRAGMENT_BIT,
      VK_SHADER_STAGE_TASK_BIT_EXT,
      VK_SHADER_STAGE_MESH_BIT_EXT};

  const VkShaderEXT shaders[] = {
      VK_NULL_HANDLE,  // No vertex shader
      VK_NULL_HANDLE,  // No Tessellation Control
      VK_NULL_HANDLE,  // No Tessellation Eval
      VK_NULL_HANDLE,  // No Geometry
      fragmentShader, taskShader, m_meshShader,
  };
  vkCmdBindShadersEXT(cmd, 7, stages, shaders);

  // Vertex Input is not needed for Mesh Shaders
  vkCmdSetVertexInputEXT(cmd, 0, nullptr, 0, nullptr);
  vkCmdSetPrimitiveTopologyEXT(cmd, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);

  const VkPushConstantsInfo pushInfo{
      .sType = VK_STRUCTURE_TYPE_PUSH_CONSTANTS_INFO,
      .layout = m_pipelineLayout,
      .stageFlags = kPushConstants.stageFlags,
      .offset = kPushConstants.offset,
      .size = kPushConstants.size,
      .pValues = &constants,
  };
  vkCmdPushConstants2(cmd, &pushInfo);
}

/**********************************************************/
VkShaderEXT VulkanMeshletDrawer::createShader(
    const VkShaderModuleCreateInfo& code, VkShaderStageFlagBits stage,
    VkShaderStageFlags nextStage, const char* entryPoint,
    uint32_t workgroupSize) const
/**********************************************************/
{
  const auto layouts = descriptorSetLayouts();
  nvvk::Specialization specialization;
  if (workgroupSize > 0)
  {
    specialization.add(0, int32_t(workgroupSize));
  }
  const VkShaderCreateInfoEXT shaderInfo{
      .sType = VK_STRUCTURE_TYPE_SHADER_CREATE_INFO_EXT,
      .stage = stage,
      .nextStage = nextStage,
      .codeType = VK_SHADER_CODE_TYPE_SPIRV_EXT,
      .codeSize = code.codeSize,
      .pCode = code.pCode,
      .pName = entryPoint,
      .setLayoutCount = uint32_t(layouts.size()),
      .pSetLayouts = layouts.data(),
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &kPushConstants,
      .pSpecializationInfo = specialization.getSpecializationInfo(),
  };
  VkShaderEXT shader = VK_NULL_HANDLE;
  NVVK_CHECK(vkCreateShadersEXT(m_context->getDevice(), 1U, &shaderInfo,
                                nullptr, &shader));
  return shader;
}

/**********************************************************/
std::array<VkDescriptorSetLayout, 2>
VulkanMeshletDrawer::descriptorSetLayouts() const
/**********************************************************/
{
  return {m_assets->getDesriptorPack().getLayout(), m_passDescPack.getLayout()};
}

/**********************************************************/
void VulkanMeshletDrawer::createPipelineLayout()
/**********************************************************/
{
  const auto layouts = descriptorSetLayouts();
  const VkPipelineLayoutCreateInfo pipelineLayoutInfo{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = uint32_t(layouts.size()),
      .pSetLayouts = layouts.data(),
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &kPushConstants,
  };
  NVVK_CHECK(vkCreatePipelineLayout(m_context->getDevice(), &pipelineLayoutInfo,
                                    nullptr, &m_pipelineLayout));
  NVVK_DBG_NAME(m_pipelineLayout);
}

/**********************************************************/
void VulkanMeshletDrawer::createShaders()
/**********************************************************/
{
  SCOPED_TIMER_FUNC();

  const VkShaderModuleCreateInfo taskCode =
      VulkanSlangCompiler::instance().compile("meshlet_task.slang",
                                              meshlet_task_slang);
  const WorkgroupSizes& sizes = m_context->getWorkgroupSizes();
  m_taskShader =
      createShader(taskCode, VK_SHADER_STAGE_TASK_BIT_EXT,
                   VK_SHADER_STAGE_MESH_BIT_EXT, "taskMain", sizes.task);
  m_cutoutTaskShader =
      createShader(taskCode, VK_SHADER_STAGE_TASK_BIT_EXT,
                   VK_SHADER_STAGE_MESH_BIT_EXT, "taskCutoutMain", sizes.task);
  m_visibleTaskShader =
      createShader(taskCode, VK_SHADER_STAGE_TASK_BIT_EXT,
                   VK_SHADER_STAGE_MESH_BIT_EXT, "taskVisibleMain", sizes.task);
  m_meshShader =
      createShader(VulkanSlangCompiler::instance().compile("meshlet_mesh.slang",
                                                           meshlet_mesh_slang),
                   VK_SHADER_STAGE_MESH_BIT_EXT, VK_SHADER_STAGE_FRAGMENT_BIT,
                   "meshMain", sizes.mesh);
}

}  // namespace vkb
