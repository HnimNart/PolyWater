#include "vulkan_sky_pass.hpp"

#include <shaders/shared/structs.h>

#include <backend/vulkan/core/vulkan_render_context.hpp>
#include <nvvk/check_error.hpp>
#include <nvvk/compute_pipeline.hpp>
#include <nvvk/debug_util.hpp>
#include <nvvk/specialization.hpp>

// Shader bytecode
#include "_autogen/sky_simple.slang.h"
#include "scene/resources/scene.hpp"

namespace vkb
{

/**********************************************************/
VulkanSkyPass::VulkanSkyPass(VulkanContextManager* context,
                             const nvvk::DescriptorPack& descPack) :
    m_core(context), m_descPack(descPack)
/**********************************************************/
{
}

/**********************************************************/
void VulkanSkyPass::init()
/**********************************************************/
{
  m_device = m_core->getDevice();

  // 1. Descriptor Set Layout (Push Descriptors)
  const auto layoutBindings = std::to_array<VkDescriptorSetLayoutBinding>({
      {.binding = shaderio::SkyBindings::eSkyOutImage,
       .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
       .descriptorCount = 1,
       .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
  });

  const VkDescriptorSetLayoutCreateInfo descLayoutInfo{
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT,
      .bindingCount = uint32_t(layoutBindings.size()),
      .pBindings = layoutBindings.data(),
  };
  NVVK_CHECK(vkCreateDescriptorSetLayout(m_device, &descLayoutInfo, nullptr,
                                         &m_descriptorSetLayout));

  // 2. Pipeline Layout
  auto pushConstantRanges = std::to_array<VkPushConstantRange>({
      {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
       .offset = 0,
       .size = sizeof(shaderio::PushConstant)},
  });

  // Set 0: scene textures, set 1: output image
  const VkDescriptorSetLayout layouts[] = {m_descPack.getLayout(),
                                           m_descriptorSetLayout};

  const VkPipelineLayoutCreateInfo pipeLayoutInfo{
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = uint32_t(std::size(layouts)),
      .pSetLayouts = layouts,
      .pushConstantRangeCount = uint32_t(pushConstantRanges.size()),
      .pPushConstantRanges = pushConstantRanges.data(),
  };
  NVVK_CHECK(vkCreatePipelineLayout(m_device, &pipeLayoutInfo, nullptr,
                                    &m_pipelineLayout));

  const std::span<const uint32_t> sky_simple_slang_spirv(sky_simple_slang);
  nvvk::Specialization specialization;
  specialization.add(0, int32_t(m_core->getWorkgroupSizes().compute));
  // 3. Shader Object (using VK_EXT_shader_object)
  VkShaderCreateInfoEXT shaderInfo{
      .sType = VK_STRUCTURE_TYPE_SHADER_CREATE_INFO_EXT,
      .stage = VK_SHADER_STAGE_COMPUTE_BIT,
      .codeType = VK_SHADER_CODE_TYPE_SPIRV_EXT,
      .codeSize = sky_simple_slang_spirv.size_bytes(),
      .pCode = sky_simple_slang_spirv.data(),
      .pName = "main",
      .setLayoutCount = uint32_t(std::size(layouts)),
      .pSetLayouts = layouts,
      .pushConstantRangeCount = uint32_t(pushConstantRanges.size()),
      .pPushConstantRanges = pushConstantRanges.data(),
      .pSpecializationInfo = specialization.getSpecializationInfo(),
  };
  vkCreateShadersEXT(m_device, 1U, &shaderInfo, nullptr, &m_shader);
}

/**********************************************************/
void VulkanSkyPass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.write(RenderOutput::Linear, PipelineStage::Compute,
                ResourceState::General);
}

/**********************************************************/
void VulkanSkyPass::execute(IRenderContext& ctx)
/**********************************************************/
{
  const auto& vkCtx = VulkanRenderContext::get(ctx);
  const shaderio::Light& light = vkCtx.sceneResources->sceneInfo.light;

  if (!light.useSky && !light.useEnv)
    return;

#ifdef PROFILE_APP
  core::ProfilerTimeline::FrameSectionID _profId{};
  const bool _profActive = (m_gpuTimer != nullptr);
  if (_profActive)
    _profId =
        m_gpuTimer->cmdFrameBeginSection(vkCtx.cmdBuffer, std::string(name()));
#endif

  NVVK_DBG_SCOPE(vkCtx.cmdBuffer);
  const VkExtent2D size = vkCtx.gBuffers->getSize();

  // Bind Shader Object
  const VkShaderStageFlagBits stages[] = {VK_SHADER_STAGE_COMPUTE_BIT};
  vkCmdBindShadersEXT(vkCtx.cmdBuffer, 1, stages, &m_shader);

  vkCmdPushConstants(vkCtx.cmdBuffer, m_pipelineLayout,
                     VK_SHADER_STAGE_COMPUTE_BIT, 0,
                     sizeof(shaderio::PushConstant), &vkCtx.pushValues);

  vkCmdBindDescriptorSets(vkCtx.cmdBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
                          m_pipelineLayout, 0, 1, m_descPack.getSetPtr(), 0,
                          nullptr);

  // Update Push Descriptor
  VkDescriptorImageInfo ioInfo =
      vkCtx.gBuffers->getDescriptorImageInfo(RenderOutput::Linear);
  VkWriteDescriptorSet write{
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .dstBinding = shaderio::SkyBindings::eSkyOutImage,
      .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
      .pImageInfo = &ioInfo,
  };
  vkCmdPushDescriptorSetKHR(vkCtx.cmdBuffer, VK_PIPELINE_BIND_POINT_COMPUTE,
                            m_pipelineLayout, 1, 1, &write);

  const VkExtent2D groups =
      nvvk::getGroupCounts(size, m_core->getWorkgroupSizes().compute);
  vkCmdDispatch(vkCtx.cmdBuffer, groups.width, groups.height, 1);

#ifdef PROFILE_APP
  if (_profActive)
    m_gpuTimer->cmdFrameEndSection(vkCtx.cmdBuffer, _profId);
#endif
}

/**********************************************************/
void VulkanSkyPass::deinit()
/**********************************************************/
{
  vkDestroyShaderEXT(m_device, m_shader, nullptr);
  vkDestroyDescriptorSetLayout(m_device, m_descriptorSetLayout, nullptr);
  vkDestroyPipelineLayout(m_device, m_pipelineLayout, nullptr);
}

}  // namespace vkb
