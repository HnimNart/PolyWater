#include "vulkan_ray_trace_pass.hpp"

#include <shaders/shared/bindings.h>
#include <shaders/shared/structs.h>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

#include <nvvk/check_error.hpp>
#include <nvvk/debug_util.hpp>
#include <nvvk/gbuffers.hpp>

#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "core/timers.hpp"
#include "renderer/interfaces/renderer_interface.hpp"

namespace vkb
{

/**********************************************************/
VulkanRayTracePass::VulkanRayTracePass(VulkanContextManager* contextManager,
                                       const nvvk::DescriptorPack& descPack,
                                       ShaderManager* shaderManager,
                                       VulkanAccelerationStructures* accel,
                                       RayTraceShaderNames shaderNames) :
    m_context_manager(contextManager), m_sharedDescPack(descPack),
    m_accel(accel), m_shaderNames(std::move(shaderNames))
/**********************************************************/
{
  m_shaderManager = shaderManager;
}

/**********************************************************/
void VulkanRayTracePass::init()
/**********************************************************/
{
  createPipeline();
}

/**********************************************************/
void VulkanRayTracePass::deinit()
/**********************************************************/
{
  vkDestroyPipelineLayout(m_context_manager->getDevice(), m_pipelineLayout,
                          nullptr);
  vkDestroyPipeline(m_context_manager->getDevice(), m_pipeline, nullptr);
  m_RayTraceDescPack.deinit();
  m_context_manager->getAllocator().destroyBuffer(m_sbtBuffer);
  m_sbtGenerator.deinit();
}

/**********************************************************/
void VulkanRayTracePass::setup(PassBuilder& builder)
/**********************************************************/
{
  // Ray tracing output: writing to the Linear Color buffer
  // We use General state because it's a Storage Image write
  builder.write(RenderOutput::Linear, PipelineStage::RayTracing,
                ResourceState::General);
  builder.write(RenderOutput::AccumLinear, PipelineStage::RayTracing,
                ResourceState::General);
  builder.write(RenderOutput::Albedo, PipelineStage::RayTracing,
                ResourceState::General);
  builder.write(RenderOutput::Normal, PipelineStage::RayTracing,
                ResourceState::General);

  // Ray tracing input: The TLAS is an acceleration structure (Read)
}

/**********************************************************/
void VulkanRayTracePass::createPipeline()
/**********************************************************/
{
  // Get ray tracing properties
  VkPhysicalDeviceProperties2 prop2{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
  prop2.pNext = &m_properties;
  vkGetPhysicalDeviceProperties2(m_context_manager->getPhysicalDevice(),
                                 &prop2);

  // Initialize SBT generator
  m_sbtGenerator.init(m_context_manager->getDevice(), m_properties);

  createRayTracingPipeline();
}

/**********************************************************/
void VulkanRayTracePass::createRayTracingPipeline()
/**********************************************************/
{
  // Set up ray tracing pipeline infrastructure
  createDescriptorLayout();  // Create descriptor layout
  createPipelineSBT();       // Create pipeline structure and SBT
}

/**********************************************************/
void VulkanRayTracePass::createDescriptorLayout()
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  nvvk::DescriptorBindings bindings;
  bindings.addBinding(
      {.binding = shaderio::BindRayTrace::eTlas,
       .descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR,
       .descriptorCount = 1,
       .stageFlags = VK_SHADER_STAGE_ALL});
  bindings.addBinding({.binding = shaderio::BindRayTrace::eOutImage,
                       .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                       .descriptorCount = 1,
                       .stageFlags = VK_SHADER_STAGE_ALL});
  bindings.addBinding({.binding = shaderio::BindRayTrace::eAccumImage,
                       .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                       .descriptorCount = 1,
                       .stageFlags = VK_SHADER_STAGE_ALL});
  bindings.addBinding({.binding = shaderio::BindRayTrace::eAlbedoImage,
                       .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                       .descriptorCount = 1,
                       .stageFlags = VK_SHADER_STAGE_ALL});
  bindings.addBinding({.binding = shaderio::BindRayTrace::eNormalImage,
                       .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                       .descriptorCount = 1,
                       .stageFlags = VK_SHADER_STAGE_ALL});

  // Creating a PUSH descriptor set and set layout from the bindings
  m_RayTraceDescPack.init(
      bindings, m_context_manager->getDevice(), 0,
      VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR);
}

/**********************************************************/
void VulkanRayTracePass::createPipelineSBT()
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  // Cleanup existing pipeline
  vkDestroyPipeline(m_context_manager->getDevice(), m_pipeline, nullptr);
  vkDestroyPipelineLayout(m_context_manager->getDevice(), m_pipelineLayout,
                          nullptr);

  m_shaderCode.clear();
  // Reserving space: Raygen + 2 Miss (Radiance & Shadow) + Any-hit + Registry
  m_shaderCode.reserve(m_shaderManager->getRegistry().size() + 4);

  std::vector<VkPipelineShaderStageCreateInfo> stages;
  std::vector<VkRayTracingShaderGroupCreateInfoKHR> shader_groups;

  // --- RAYGEN STAGE (Index 0) ---

  const RaygenEntry& raygen = m_shaderManager->getRaygen(m_shaderNames.raygen);
  m_shaderCode.push_back(
      VulkanSlangCompiler::instance().compile(raygen.filename, raygen.spirv));
  stages.push_back(
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .pNext = &m_shaderCode.back(),
       .stage = VK_SHADER_STAGE_RAYGEN_BIT_KHR,
       .pName = raygen.entryPoint.c_str()});

  shader_groups.push_back(
      {.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
       .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR,
       .generalShader = 0,  // Points to Raygen stage
       .closestHitShader = VK_SHADER_UNUSED_KHR,
       .anyHitShader = VK_SHADER_UNUSED_KHR,
       .intersectionShader = VK_SHADER_UNUSED_KHR});

  // --- 2. MISS STAGES ---

  // Miss Stage 0: Radiance/Sky (Index 1)
  const MissEntry& miss = m_shaderManager->getMiss(m_shaderNames.miss);
  m_shaderCode.push_back(
      VulkanSlangCompiler::instance().compile(miss.filename, miss.spirv));
  stages.push_back(
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .pNext = &m_shaderCode.back(),
       .stage = VK_SHADER_STAGE_MISS_BIT_KHR,
       .pName = miss.entryPoint.c_str()});

  shader_groups.push_back(
      {.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
       .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR,
       .generalShader = 1,  // Points to Radiance Miss stage
       .closestHitShader = VK_SHADER_UNUSED_KHR,
       .anyHitShader = VK_SHADER_UNUSED_KHR,
       .intersectionShader = VK_SHADER_UNUSED_KHR});

  // Miss Stage 1: Shadow (Index 2)
  const MissEntry& missShadow =
      m_shaderManager->getMiss(m_shaderNames.shadowMiss);
  m_shaderCode.push_back(VulkanSlangCompiler::instance().compile(
      missShadow.filename, missShadow.spirv));

  stages.push_back(
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .pNext = &m_shaderCode.back(),
       .stage = VK_SHADER_STAGE_MISS_BIT_KHR,
       .pName = missShadow.entryPoint.c_str()});

  shader_groups.push_back(
      {.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
       .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR,
       .generalShader = 2,  // Points to Shadow Miss stage
       .closestHitShader = VK_SHADER_UNUSED_KHR,
       .anyHitShader = VK_SHADER_UNUSED_KHR,
       .intersectionShader = VK_SHADER_UNUSED_KHR});

  // --- 3. HIT GROUPS ---

  // Shared by all materials. It only runs for cutout instances.
  const AnyHitEntry& anyHit = m_shaderManager->getAnyHit(m_shaderNames.anyHit);
  const uint32_t anyHitStageIndex = static_cast<uint32_t>(stages.size());
  m_shaderCode.push_back(
      VulkanSlangCompiler::instance().compile(anyHit.filename, anyHit.spirv));
  stages.push_back(
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .pNext = &m_shaderCode.back(),
       .stage = VK_SHADER_STAGE_ANY_HIT_BIT_KHR,
       .pName = anyHit.entryPoint.c_str()});

  for (auto& [type, entry] : m_shaderManager->getRegistry())
  {
    uint32_t currentStageIndex = static_cast<uint32_t>(stages.size());
    m_shaderCode.push_back(
        VulkanSlangCompiler::instance().compile(entry.filename));

    stages.push_back(
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .pNext = &m_shaderCode.back(),
         .stage = VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR,
         .pName = entry.entryPoint.c_str()});

    // The sbtIndex is relative to the start of the hit group section.
    // We have 1 Raygen group and 2 Miss groups, so we subtract 3.
    entry.sbtIndex = static_cast<uint32_t>(shader_groups.size()) - 3;

    shader_groups.push_back(
        {.sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
         .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR,
         .generalShader = VK_SHADER_UNUSED_KHR,
         .closestHitShader = currentStageIndex,
         .anyHitShader = anyHitStageIndex,
         .intersectionShader = VK_SHADER_UNUSED_KHR});
  }

  // --- 4. PIPELINE CREATION ---
  const VkPushConstantRange push_constant{VK_SHADER_STAGE_ALL, 0,
                                          sizeof(shaderio::PushConstant)};
  std::array<VkDescriptorSetLayout, 2> layouts = {
      m_sharedDescPack.getLayout(), m_RayTraceDescPack.getLayout()};

  VkPipelineLayoutCreateInfo pipeline_layout_create_info{
      VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pipeline_layout_create_info.pushConstantRangeCount = 1;
  pipeline_layout_create_info.pPushConstantRanges = &push_constant;
  pipeline_layout_create_info.setLayoutCount = uint32_t(layouts.size());
  pipeline_layout_create_info.pSetLayouts = layouts.data();

  NVVK_CHECK(vkCreatePipelineLayout(m_context_manager->getDevice(),
                                    &pipeline_layout_create_info, nullptr,
                                    &m_pipelineLayout));

  VkRayTracingPipelineCreateInfoKHR rtPipelineInfo{
      VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR};
  rtPipelineInfo.stageCount = static_cast<uint32_t>(stages.size());
  rtPipelineInfo.pStages = stages.data();
  rtPipelineInfo.groupCount = static_cast<uint32_t>(shader_groups.size());
  rtPipelineInfo.pGroups = shader_groups.data();
  // Only raygen calls TraceRay: bounces loop there, and shadows use ray queries
  rtPipelineInfo.maxPipelineRayRecursionDepth = 1;
  rtPipelineInfo.layout = m_pipelineLayout;

  NVVK_CHECK(vkCreateRayTracingPipelinesKHR(m_context_manager->getDevice(), {},
                                            {}, 1, &rtPipelineInfo, nullptr,
                                            &m_pipeline));

  createShaderBindingTable(rtPipelineInfo);
}

/**********************************************************/
void VulkanRayTracePass::createShaderBindingTable(
    const VkRayTracingPipelineCreateInfoKHR& rtPipelineInfo)
/**********************************************************/
{
  SCOPED_TIMER_FUNC();

  m_context_manager->getAllocator().destroyBuffer(
      m_sbtBuffer);  // Cleanup when re-creating

  // Calculate required SBT buffer size
  size_t bufferSize =
      m_sbtGenerator.calculateSBTBufferSize(m_pipeline, rtPipelineInfo);

  // Create SBT buffer
  NVVK_CHECK(m_context_manager->getAllocator().createBuffer(
      m_sbtBuffer, bufferSize, VK_BUFFER_USAGE_2_SHADER_BINDING_TABLE_BIT_KHR,
      VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
      VMA_ALLOCATION_CREATE_MAPPED_BIT |
          VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT,
      m_sbtGenerator.getBufferAlignment()));
  NVVK_DBG_NAME(m_sbtBuffer.buffer);

  // Populate the SBT buffer
  NVVK_CHECK(m_sbtGenerator.populateSBTBuffer(m_sbtBuffer.address, bufferSize,
                                              m_sbtBuffer.mapping));
}

/**********************************************************/
void VulkanRayTracePass::execute(IRenderContext& ctx)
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

  recordRays(cmd, vkCtx.pushValues, gBuffers->getSize(),
             gBuffers->getColorImageView(RenderOutput::Linear),
             gBuffers->getColorImageView(RenderOutput::AccumLinear),
             gBuffers->getColorImageView(RenderOutput::Albedo),
             gBuffers->getColorImageView(RenderOutput::Normal));

#ifdef PROFILE_APP
  if (_profActive)
    m_gpuTimer->cmdFrameEndSection(cmd, _profId);
#endif
}

/**********************************************************/
void VulkanRayTracePass::recordLightmapBake(
    const LightmapBakeRecordParams& params)
/**********************************************************/
{
  assert(m_shaderNames.raygen == "Lightmap Bake");
  recordRays(params.cmd, params.constants, params.size, params.output,
             params.geometricNormals, params.positions, params.normals);
}

/**********************************************************/
void VulkanRayTracePass::recordRays(VkCommandBuffer cmd,
                                    const shaderio::PushConstant& constants,
                                    VkExtent2D size, VkImageView output,
                                    VkImageView accumulation,
                                    VkImageView albedo, VkImageView normal)
/**********************************************************/
{
  // Ray trace pipeline binding
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, m_pipeline);

  // Bind shared descriptor sets (Raster)
  const VkBindDescriptorSetsInfo bindDescriptorSetsInfo{
      .sType = VK_STRUCTURE_TYPE_BIND_DESCRIPTOR_SETS_INFO,
      .stageFlags = VK_SHADER_STAGE_ALL,
      .layout = m_pipelineLayout,
      .firstSet = 0,
      .descriptorSetCount = 1,
      .pDescriptorSets = m_sharedDescPack.getSetPtr()};
  vkCmdBindDescriptorSets2(cmd, &bindDescriptorSetsInfo);

  // Push descriptor sets for ray tracing
  nvvk::WriteSetContainer write{};
  write.append(m_RayTraceDescPack.makeWrite(shaderio::BindRayTrace::eTlas),
               m_accel->tlas());
  write.append(m_RayTraceDescPack.makeWrite(shaderio::BindRayTrace::eOutImage),
               output, VK_IMAGE_LAYOUT_GENERAL);
  write.append(
      m_RayTraceDescPack.makeWrite(shaderio::BindRayTrace::eAccumImage),
      accumulation, VK_IMAGE_LAYOUT_GENERAL);
  write.append(
      m_RayTraceDescPack.makeWrite(shaderio::BindRayTrace::eAlbedoImage),
      albedo, VK_IMAGE_LAYOUT_GENERAL);
  write.append(
      m_RayTraceDescPack.makeWrite(shaderio::BindRayTrace::eNormalImage),
      normal, VK_IMAGE_LAYOUT_GENERAL);
  vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR,
                            m_pipelineLayout, 1, write.size(), write.data());

  // Push constants
  const VkPushConstantsInfo pushInfo{.sType =
                                         VK_STRUCTURE_TYPE_PUSH_CONSTANTS_INFO,
                                     .layout = m_pipelineLayout,
                                     .stageFlags = VK_SHADER_STAGE_ALL,
                                     .size = sizeof(shaderio::PushConstant),
                                     .pValues = &constants};
  vkCmdPushConstants2(cmd, &pushInfo);

  // Ray trace
  const nvvk::SBTGenerator::Regions& regions = m_sbtGenerator.getSBTRegions();
  vkCmdTraceRaysKHR(cmd, &regions.raygen, &regions.miss, &regions.hit,
                    &regions.callable, size.width, size.height, 1);
}

}  // namespace vkb
