#include "vulkan_lightmap_bake_pass.hpp"

#include <cmath>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <nvvk/barriers.hpp>
#include <nvvk/default_structs.hpp>

#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/translator.hpp"
#include "passes/vulkan_ray_trace_pass.hpp"
#include "renderer/vulkan/vulkan_acceleration_structures.hpp"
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

struct LightmapBakePassState
{
  VulkanContextManager& context;
  VulkanSceneAssetManager& assets;
  VulkanAccelerationStructures& acceleration;
  ShaderManager& shaderManager;
  const scene::LightmapBakeParams& params;
  std::vector<glm::vec4>& result;
  BakeResources resources;
  std::vector<glm::vec4> positions;
  std::vector<glm::vec4> normals;
  std::vector<glm::vec4> geometricNormals;
  std::unique_ptr<VulkanRayTracePass> rayTracePass;

  /**********************************************************/
  LightmapBakePassState(VulkanContextManager& context,
                    VulkanSceneAssetManager& assets,
                    VulkanAccelerationStructures& acceleration,
                    ShaderManager& shaderManager,
                    const scene::LightmapBakeParams& params,
                    std::vector<glm::vec4>& result) :
      context(context), assets(assets), acceleration(acceleration),
      shaderManager(shaderManager), params(params), result(result),
      resources{context.getAllocator()}
  /**********************************************************/
  {
  }

  /**********************************************************/
  void prepare()
  /**********************************************************/
  {
    const uint32_t width = params.width;
    const uint32_t height = params.height;
    const auto surface = params.surface;
    const int samples = params.samples;
    const int bounces = params.bounces;
    const uint32_t padding = params.padding;
    if (width == 0 || height == 0 || width > 8192 || height > 8192 ||
        surface.size() != size_t(width) * height || samples <= 0 ||
        samples > 65536 || bounces <= 0 || bounces > 64 || padding > 32 ||
        acceleration.tlas().accel == VK_NULL_HANDLE)
      throw std::invalid_argument("Invalid lightmap bake input");

    VkPhysicalDeviceRayTracingPipelinePropertiesKHR rayProperties{
        .sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 properties{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
        .pNext = &rayProperties};
    vkGetPhysicalDeviceProperties2(context.getPhysicalDevice(), &properties);
    if (width > properties.properties.limits.maxImageDimension2D ||
        height > properties.properties.limits.maxImageDimension2D ||
        uint64_t(width) * height > rayProperties.maxRayDispatchInvocationCount)
      throw std::invalid_argument("Lightmap exceeds Vulkan device limits");

    positions.resize(surface.size());
    normals.resize(surface.size());
    geometricNormals.resize(surface.size());
    bool hasCoverage = false;
    for (size_t i = 0; i < surface.size(); ++i)
    {
      if (surface[i].covered)
      {
        hasCoverage = true;
        const auto& p = surface[i].position;
        const auto& n = surface[i].normal;
        const auto& g = surface[i].geometricNormal;
        if (!std::isfinite(p.x) || !std::isfinite(p.y) ||
            !std::isfinite(p.z) || !std::isfinite(n.x) ||
            !std::isfinite(n.y) || !std::isfinite(n.z) ||
            !std::isfinite(glm::dot(n, n)) || glm::dot(n, n) == 0.0f ||
            !std::isfinite(g.x) || !std::isfinite(g.y) ||
            !std::isfinite(g.z) || !std::isfinite(glm::dot(g, g)) ||
            glm::dot(g, g) == 0.0f || glm::dot(n, g) < 0.0f)
          throw std::invalid_argument("Invalid covered lightmap surface sample");
      }
      positions[i] =
          glm::vec4(surface[i].position, surface[i].covered ? 1.0f : 0.0f);
      normals[i] = glm::vec4(surface[i].normal, 0.0f);
      geometricNormals[i] = glm::vec4(surface[i].geometricNormal, 0.0f);
    }
    if (!hasCoverage)
      throw std::invalid_argument("Lightmap surface has no covered texels");

    auto& uploader = context.getStagingUploader();
    if (!uploader.isAppendedEmpty())
      throw std::runtime_error("Cannot bake while other uploads are pending");
    createImage(resources.allocator, resources.positions, width, height);
    createImage(resources.allocator, resources.normals, width, height);
    createImage(resources.allocator, resources.geometricNormals, width, height);
    createImage(resources.allocator, resources.output, width, height);
    check(resources.allocator.createBuffer(
              resources.readback, surface.size() * sizeof(glm::vec4),
              VK_BUFFER_USAGE_TRANSFER_DST_BIT, VMA_MEMORY_USAGE_AUTO_PREFER_HOST,
              VMA_ALLOCATION_CREATE_MAPPED_BIT |
                  VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT),
          "Create lightmap readback buffer");
    if (!resources.readback.mapping)
      throw std::runtime_error("Lightmap readback buffer is not mapped");
  }

  /**********************************************************/
  void upload()
  /**********************************************************/
  {
    auto& uploader = context.getStagingUploader();
    StagingBatchGuard guard{uploader};
    check(uploader.appendImage(resources.positions, std::span(positions),
                               VK_IMAGE_LAYOUT_UNDEFINED),
          "Upload lightmap positions");
    check(uploader.appendImage(resources.normals, std::span(normals),
                               VK_IMAGE_LAYOUT_UNDEFINED),
          "Upload lightmap normals");
    check(uploader.appendImage(resources.geometricNormals,
                               std::span(geometricNormals),
                               VK_IMAGE_LAYOUT_UNDEFINED),
          "Upload lightmap geometric normals");

    VkCommandBuffer cmd = context.startSingleTimeCmd();
    uploader.cmdUploadAppended(cmd);
    guard.pending = false;
    context.endSingleTimeCmd(cmd);
  }

  /**********************************************************/
  void initTrace()
  /**********************************************************/
  {
    rayTracePass = std::make_unique<VulkanRayTracePass>(
        &context, assets.getDesriptorPack(), &shaderManager, &acceleration,
        RayTraceShaderNames{.raygen = "Lightmap Bake"});
    try
    {
      rayTracePass->init();
    }
    catch (...)
    {
      rayTracePass->deinit();
      rayTracePass.reset();
      throw;
    }
  }

  /**********************************************************/
  void deinitTrace()
  /**********************************************************/
  {
    if (rayTracePass)
    {
      rayTracePass->deinit();
      rayTracePass.reset();
    }
  }

  /**********************************************************/
  void trace()
  /**********************************************************/
  {
    const uint32_t width = params.width;
    const uint32_t height = params.height;
    VkCommandBuffer cmd = context.startSingleTimeCmd();
    shaderio::PushConstant constants{};
    constants.sceneInfoAddress.address =
        assets.update(cmd, params.scene.sceneInfo());
    constants.resourcesAddress.address = assets.getSceneResources();
    constants.renderParams.nSamples = params.samples;
    constants.renderParams.maxBounces = params.bounces;
    constants.renderParams.nBouncesRR = 3;
    constants.renderParams.frameIdx = params.rowOffset;
    constants.renderParams.lightmapMaxIrradiance = params.maxIrradiance;
    constants.renderParams.misEnabled = params.misEnabled ? 1u : 0u;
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
    rayTracePass->recordLightmapBake(
        {.cmd = cmd,
         .constants = constants,
         .size = {width, height},
         .output = resources.output.descriptor.imageView,
         .positions = resources.positions.descriptor.imageView,
         .normals = resources.normals.descriptor.imageView,
         .geometricNormals = resources.geometricNormals.descriptor.imageView});
    context.endSingleTimeCmd(cmd);
  }

  /**********************************************************/
  void readback()
  /**********************************************************/
  {
    const uint32_t width = params.width;
    const uint32_t height = params.height;
    const auto surface = params.surface;
    const uint32_t padding = params.padding;
    VkCommandBuffer cmd = context.startSingleTimeCmd();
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
    context.endSingleTimeCmd(cmd);
    check(resources.allocator.autoInvalidateBuffer(resources.readback),
          "Read lightmap");

    result.resize(surface.size());
    std::memcpy(result.data(), resources.readback.mapping,
                result.size() * sizeof(glm::vec4));
    scene::dilateLightmap(width, height, surface, result, padding);
  }
};

/**********************************************************/
LightmapBakePass::State LightmapBakePass::createState(
    VulkanContextManager& context, VulkanSceneAssetManager& assets,
    VulkanAccelerationStructures& acceleration, ShaderManager& shaderManager,
    const scene::LightmapBakeParams& params, std::vector<glm::vec4>& result)
/**********************************************************/
{
  return std::make_shared<LightmapBakePassState>(
      context, assets, acceleration, shaderManager, params, result);
}

/**********************************************************/
LightmapBakePass::LightmapBakePass(State state) : m_state(std::move(state))
/**********************************************************/
{
}

/**********************************************************/
void LightmapBakePass::init()
/**********************************************************/
{
}

/**********************************************************/
void LightmapBakePass::deinit()
/**********************************************************/
{
}

/**********************************************************/
PrepareLightmapBakePass::PrepareLightmapBakePass(State state) :
    LightmapBakePass(std::move(state))
/**********************************************************/
{
}

/**********************************************************/
void PrepareLightmapBakePass::setup(PassBuilder&)
/**********************************************************/
{
}

/**********************************************************/
void PrepareLightmapBakePass::execute(IRenderContext&)
/**********************************************************/
{
  m_state->prepare();
}

/**********************************************************/
std::string_view PrepareLightmapBakePass::name() const
/**********************************************************/
{
  return "PrepareLightmapBake";
}

/**********************************************************/
UploadLightmapSurfacePass::UploadLightmapSurfacePass(State state) :
    LightmapBakePass(std::move(state))
/**********************************************************/
{
}

/**********************************************************/
void UploadLightmapSurfacePass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.write(RenderOutput::BakePositions, PipelineStage::Transfer,
                ResourceState::TransferDst, true);
  builder.write(RenderOutput::BakeNormals, PipelineStage::Transfer,
                ResourceState::TransferDst, true);
  builder.write(RenderOutput::BakeGeometricNormals, PipelineStage::Transfer,
                ResourceState::TransferDst, true);
}

/**********************************************************/
void UploadLightmapSurfacePass::execute(IRenderContext&)
/**********************************************************/
{
  m_state->upload();
}

/**********************************************************/
std::string_view UploadLightmapSurfacePass::name() const
/**********************************************************/
{
  return "UploadLightmapSurface";
}

/**********************************************************/
TraceLightmapRaysPass::TraceLightmapRaysPass(State state) :
    LightmapBakePass(std::move(state))
/**********************************************************/
{
}

/**********************************************************/
void TraceLightmapRaysPass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.read(RenderOutput::BakePositions, PipelineStage::RayTracing,
               ResourceState::General);
  builder.read(RenderOutput::BakeNormals, PipelineStage::RayTracing,
               ResourceState::General);
  builder.read(RenderOutput::BakeGeometricNormals, PipelineStage::RayTracing,
               ResourceState::General);
  builder.write(RenderOutput::BakeOutput, PipelineStage::RayTracing,
                ResourceState::General);
}

/**********************************************************/
void TraceLightmapRaysPass::execute(IRenderContext&)
/**********************************************************/
{
  m_state->initTrace();
  m_state->trace();
}

/**********************************************************/
void TraceLightmapRaysPass::deinit()
/**********************************************************/
{
  m_state->deinitTrace();
}

/**********************************************************/
std::string_view TraceLightmapRaysPass::name() const
/**********************************************************/
{
  return "TraceLightmapRays";
}

/**********************************************************/
ReadbackLightmapPass::ReadbackLightmapPass(State state) :
    LightmapBakePass(std::move(state))
/**********************************************************/
{
}

/**********************************************************/
void ReadbackLightmapPass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.read(RenderOutput::BakeOutput, PipelineStage::Transfer,
               ResourceState::TransferSrc);
}

/**********************************************************/
void ReadbackLightmapPass::execute(IRenderContext&)
/**********************************************************/
{
  m_state->readback();
}

/**********************************************************/
std::string_view ReadbackLightmapPass::name() const
/**********************************************************/
{
  return "ReadbackLightmap";
}

/**********************************************************/
LightmapBakeGraphContext::LightmapBakeGraphContext(LightmapBakePass::State state) :
    m_state(std::move(state))
/**********************************************************/
{
}

/**********************************************************/
void LightmapBakeGraphContext::submitBarriers(
    const std::vector<BarrierInfo>& barriers) const
/**********************************************************/
{
  if (barriers.empty())
    return;

  VkCommandBuffer cmd = m_state->context.startSingleTimeCmd();
  std::vector<VkImageMemoryBarrier2> imageBarriers;
  imageBarriers.reserve(barriers.size());
  for (const BarrierInfo& barrier : barriers)
  {
    nvvk::Image* image = nullptr;
    switch (barrier.resource)
    {
      case RenderOutput::BakePositions: image = &m_state->resources.positions; break;
      case RenderOutput::BakeNormals: image = &m_state->resources.normals; break;
      case RenderOutput::BakeGeometricNormals:
        image = &m_state->resources.geometricNormals;
        break;
      case RenderOutput::BakeOutput: image = &m_state->resources.output; break;
      default: continue;
    }

    const VulkanStateInfo source = toVulkan(barrier.oldState);
    const VulkanStateInfo destination = toVulkan(barrier.newState);
    imageBarriers.push_back({
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = toVulkan(barrier.srcStage),
        .srcAccessMask = source.access,
        .dstStageMask = toVulkan(barrier.dstStage),
        .dstAccessMask = destination.access,
        .oldLayout = source.layout,
        .newLayout = destination.layout,
        .image = image->image,
        .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                             .baseMipLevel = 0,
                             .levelCount = 1,
                             .baseArrayLayer = 0,
                             .layerCount = 1}});
  }
  if (!imageBarriers.empty())
  {
    VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                .imageMemoryBarrierCount =
                                    uint32_t(imageBarriers.size()),
                                .pImageMemoryBarriers = imageBarriers.data()};
    vkCmdPipelineBarrier2(cmd, &dependency);
  }
  m_state->context.endSingleTimeCmd(cmd);
}

/**********************************************************/
void LightmapBakeGraphContext::activatePass(uint32_t)
/**********************************************************/
{
}

}  // namespace vkb
