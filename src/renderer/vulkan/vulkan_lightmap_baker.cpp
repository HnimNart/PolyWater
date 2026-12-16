#include "vulkan_lightmap_baker.hpp"

#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>

#include <nvvk/barriers.hpp>
#include <nvvk/default_structs.hpp>

#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "passes/vulkan_ray_trace_pass.hpp"
#include "scene/scene_resources.hpp"
#include "vulkan_scene_asset_manager.hpp"

namespace vkb
{
namespace
{

/**********************************************************/
void check(VkResult result, const char* operation)
/**********************************************************/
{
  if (result != VK_SUCCESS)
    throw std::runtime_error(std::string(operation) +
                             " failed with Vulkan error " +
                             std::to_string(int(result)));
}

struct BakeResources
{
  nvvk::ResourceAllocator& allocator;
  nvvk::Image positions;
  nvvk::Image normals;
  nvvk::Image geometricNormals;
  nvvk::Image output;
  nvvk::Buffer readback;

  /**********************************************************/
  ~BakeResources()
  /**********************************************************/
  {
    allocator.destroyImage(positions);
    allocator.destroyImage(normals);
    allocator.destroyImage(geometricNormals);
    allocator.destroyImage(output);
    allocator.destroyBuffer(readback);
  }
};

struct StagingBatchGuard
{
  nvvk::StagingUploader& uploader;
  bool pending = true;
  /**********************************************************/
  ~StagingBatchGuard()
  /**********************************************************/
  {
    if (pending)
      uploader.cancelAppended();
  }
};

/**********************************************************/
void createImage(nvvk::ResourceAllocator& allocator, nvvk::Image& image,
                 uint32_t width, uint32_t height)
/**********************************************************/
{
  VkImageCreateInfo info = DEFAULT_VkImageCreateInfo;
  info.format = VK_FORMAT_R32G32B32A32_SFLOAT;
  info.extent = {width, height, 1};
  info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
               VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  VkImageViewCreateInfo view = DEFAULT_VkImageViewCreateInfo;
  view.format = info.format;
  view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  check(allocator.createImage(image, info, view), "Create lightmap image");
}

}  // namespace

/**********************************************************/
VulkanLightmapBaker::VulkanLightmapBaker(
    VulkanContextManager& context, VulkanSceneAssetManager& assets,
    VulkanAccelerationStructures& acceleration, ShaderManager& shaderManager) :
    m_context(context), m_assets(assets), m_acceleration(acceleration),
    m_shaderManager(shaderManager)
/**********************************************************/
{
}

/**********************************************************/
VulkanLightmapBaker::~VulkanLightmapBaker()
/**********************************************************/
{
  if (m_pipeline)
    m_pipeline->deinit();
}

/**********************************************************/
std::vector<glm::vec4>
VulkanLightmapBaker::bake(const scene::LightmapBakeParams& params)
/**********************************************************/
{
  const auto& [scene, width, height, surface, samples, bounces, padding,
               rowOffset, maxIrradiance, misEnabled] = params;
  if (width == 0 || height == 0 || width > 8192 || height > 8192 ||
      surface.size() != size_t(width) * height || samples <= 0 ||
      samples > 65536 || bounces <= 0 || bounces > 64 || padding > 32 ||
      m_acceleration.tlas().accel == VK_NULL_HANDLE)
    throw std::invalid_argument("Invalid lightmap bake input");

  VkPhysicalDeviceRayTracingPipelinePropertiesKHR rayProperties{
      .sType =
          VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR};
  VkPhysicalDeviceProperties2 properties{
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
      .pNext = &rayProperties};
  vkGetPhysicalDeviceProperties2(m_context.getPhysicalDevice(), &properties);
  if (width > properties.properties.limits.maxImageDimension2D ||
      height > properties.properties.limits.maxImageDimension2D ||
      uint64_t(width) * height > rayProperties.maxRayDispatchInvocationCount)
    throw std::invalid_argument("Lightmap exceeds Vulkan device limits");

  std::vector<glm::vec4> positions(surface.size());
  std::vector<glm::vec4> normals(surface.size());
  std::vector<glm::vec4> geometricNormals(surface.size());
  bool hasCoverage = false;
  for (size_t i = 0; i < surface.size(); ++i)
  {
    if (surface[i].covered)
    {
      hasCoverage = true;
      const auto& p = surface[i].position;
      const auto& n = surface[i].normal;
      const auto& g = surface[i].geometricNormal;
      if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
          !std::isfinite(n.x) || !std::isfinite(n.y) || !std::isfinite(n.z) ||
          !std::isfinite(glm::dot(n, n)) || glm::dot(n, n) == 0.0f ||
          !std::isfinite(g.x) || !std::isfinite(g.y) || !std::isfinite(g.z) ||
          !std::isfinite(glm::dot(g, g)) || glm::dot(g, g) == 0.0f ||
          glm::dot(n, g) < 0.0f)
        throw std::invalid_argument("Invalid covered lightmap surface sample");
    }
    positions[i] =
        glm::vec4(surface[i].position, surface[i].covered ? 1.0f : 0.0f);
    normals[i] = glm::vec4(surface[i].normal, 0.0f);
    geometricNormals[i] = glm::vec4(surface[i].geometricNormal, 0.0f);
  }
  if (!hasCoverage)
    throw std::invalid_argument("Lightmap surface has no covered texels");

  m_context.waitForDeviceIdle();
  auto& allocator = m_context.getAllocator();
  auto& uploader = m_context.getStagingUploader();
  if (!uploader.isAppendedEmpty())
    throw std::runtime_error("Cannot bake while other uploads are pending");
  BakeResources resources{allocator};
  createImage(allocator, resources.positions, width, height);
  createImage(allocator, resources.normals, width, height);
  createImage(allocator, resources.geometricNormals, width, height);
  createImage(allocator, resources.output, width, height);
  const VkDeviceSize sizeBytes = surface.size() * sizeof(glm::vec4);
  check(allocator.createBuffer(
            resources.readback, sizeBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
            VMA_ALLOCATION_CREATE_MAPPED_BIT |
                VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT),
        "Create lightmap readback buffer");
  if (!resources.readback.mapping)
    throw std::runtime_error("Lightmap readback buffer is not mapped");
  if (!m_pipeline)
  {
    auto pipeline = std::make_unique<VulkanRayTracePass>(
        &m_context, m_assets.getDesriptorPack(), &m_shaderManager,
        &m_acceleration, RayTraceShaderNames{.raygen = "Lightmap Bake"});
    try
    {
      pipeline->init();
    }
    catch (...)
    {
      pipeline->deinit();
      throw;
    }
    m_pipeline = std::move(pipeline);
  }

  StagingBatchGuard stagingGuard{uploader};
  check(uploader.appendImage(resources.positions, std::span(positions),
                             VK_IMAGE_LAYOUT_GENERAL),
        "Upload lightmap positions");
  check(uploader.appendImage(resources.normals, std::span(normals),
                             VK_IMAGE_LAYOUT_GENERAL),
        "Upload lightmap normals");
  check(uploader.appendImage(resources.geometricNormals,
                             std::span(geometricNormals),
                             VK_IMAGE_LAYOUT_GENERAL),
        "Upload lightmap geometric normals");

  VkCommandBuffer cmd = m_context.startSingleTimeCmd();
  uploader.cmdUploadAppended(cmd);
  stagingGuard.pending = false;
  nvvk::cmdImageMemoryBarrier(cmd, resources.output,
                              {.newLayout = VK_IMAGE_LAYOUT_GENERAL});
  shaderio::PushConstant constants{};
  constants.sceneInfoAddress.address = m_assets.update(cmd, scene.sceneInfo());
  constants.resourcesAddress.address = m_assets.getSceneResources();
  constants.renderParams.nSamples = samples;
  constants.renderParams.maxBounces = bounces;
  constants.renderParams.nBouncesRR = 3;
  constants.renderParams.frameIdx = rowOffset;
  constants.renderParams.lightmapMaxIrradiance = maxIrradiance;
  constants.renderParams.misEnabled = misEnabled ? 1u : 0u;
  VkMemoryBarrier2 sceneBarrier{
      .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
      .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR,
      .dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT};
  VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                              .memoryBarrierCount = 1,
                              .pMemoryBarriers = &sceneBarrier};
  vkCmdPipelineBarrier2(cmd, &dependency);
  m_pipeline->recordLightmapBake(
      {.cmd = cmd,
       .constants = constants,
       .size = {width, height},
       .output = resources.output.descriptor.imageView,
       .positions = resources.positions.descriptor.imageView,
       .normals = resources.normals.descriptor.imageView,
       .geometricNormals = resources.geometricNormals.descriptor.imageView});
  nvvk::cmdImageMemoryBarrier(
      cmd, resources.output,
      {.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
       .srcStageMask = VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR,
       .dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
       .srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT,
       .dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT});
  VkBufferImageCopy copy{};
  copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.imageExtent = {width, height, 1};
  vkCmdCopyImageToBuffer(cmd, resources.output.image,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         resources.readback.buffer, 1, &copy);
  nvvk::cmdBufferMemoryBarrier(
      cmd, {.buffer = resources.readback.buffer,
            .srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
            .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT});
  m_context.endSingleTimeCmd(cmd);
  check(allocator.autoInvalidateBuffer(resources.readback), "Read lightmap");

  std::vector<glm::vec4> result(surface.size());
  std::memcpy(result.data(), resources.readback.mapping, sizeBytes);
  scene::dilateLightmap(width, height, surface, result, padding);
  return result;
}
}  // namespace vkb
