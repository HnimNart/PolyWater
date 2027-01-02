#include "vulkan_renderer.hpp"

#include "backend/vulkan/compiler/vulkan_slang_compiler.hpp"
#include "backend/vulkan/core/vulkan_backend.hpp"
#include "backend/vulkan/core/vulkan_frame_synchronization_manager.hpp"
#include "core/timers.hpp"
#include "nvvk/check_error.hpp"
#include "nvvk/debug_util.hpp"
#include "nvvk/formats.hpp"
#include "nvvk/gbuffers.hpp"
#include "nvvk/helpers.hpp"
#include "passes/vulkan_tone_map_pass.hpp"
#include "renderer/camera_jitter.hpp"
#include "renderer/graph_features.hpp"
#include "renderer/interfaces/denoise_pass_interface.hpp"
#include "renderer/interfaces/tone_mapper_interface.hpp"
#include "scene/resources/scene_resources.hpp"
#include "shaders/shared/structs.h"
#include "vulkan_lightmap_baker.hpp"
#include "vulkan_scene_asset_manager.hpp"

namespace vkb
{

/**********************************************************/
VulkanRenderer::VulkanRenderer(VulkanBackend* backend,
                               const std::vector<std::filesystem::path>& paths)
/**********************************************************/
{
  VulkanSlangCompiler::instance().init(paths, std::filesystem::path(ROOT_DIR) /
                                                  ".cache" / "shaders");
  m_context = backend->getContextManager();
  m_frameSyncManager = backend->getFrameSyncManager();
  m_swapchain_manager = backend->getSwapchainManager();
  m_resources = std::make_shared<VulkanSceneAssetManager>(
      m_context, m_frameSyncManager->getFrameTimelineSemaphore());
  m_accel = VulkanAccelerationStructures::create(m_context);
  m_gBuffers = std::make_unique<nvvk::GBuffer>();

#ifdef PROFILE_APP
  m_gpuTimer = backend->getGpuTimer();
#endif

  initGBuffers();
  registerShaders();
}

VulkanRenderer::~VulkanRenderer() = default;

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

/**********************************************************/
void VulkanRenderer::init(const std::string& mode)
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  buildGraph(m_pipelineManager.resolveMode(mode));
}

/**********************************************************/
void VulkanRenderer::clear()
/**********************************************************/
{
  m_context->waitForDeviceIdle();
  m_lightmapBaker.reset();
  m_lightmapPreview.meshes.clear();
  m_lightmapPreviewRevision.reset();
  m_resources->clear();
  if (m_graph)
  {
    m_graph->deinit();
  }
}

/**********************************************************/
void VulkanRenderer::deinit()
/**********************************************************/
{
  m_context->waitForDeviceIdle();
  m_lightmapBaker.reset();
  m_lightmapPreview.meshes.clear();
  m_lightmapPreviewRevision.reset();
  m_graph->deinit();
  m_gBuffers->deinit();
  m_accel.reset();
  m_resources->deinit();
  destroyHiZBuffer();
}

/**********************************************************/
void VulkanRenderer::registerShaders()
/**********************************************************/
{
  m_shaderManager.registerRaygen("Path Tracing", "pathtracing");
  m_shaderManager.registerRaygen("Lightmap Bake", "bake_lightmap");
  m_shaderManager.registerMiss("Radiance Miss", "miss");
  m_shaderManager.registerMiss("Shadow Miss", "shadow_miss");
  m_shaderManager.registerAnyHit("Cutout Any Hit", "cutout");
  m_shaderManager.registerMaterial(MaterialType::eDiffuse, "diffuse");
  m_shaderManager.registerMaterial(MaterialType::eGltfPbr, "gltf");
  m_shaderManager.registerMaterial(MaterialType::eNormals, "normals");
  m_shaderManager.registerMaterial(MaterialType::eDieletrics, "dielectric");
  m_shaderManager.registerMaterial(MaterialType::eMirror, "mirror");
  m_shaderManager.registerMaterial(MaterialType::eVolumetric, "volumetric");
  m_shaderManager.registerMaterial(MaterialType::eEmissive, "emissive");
}

/**********************************************************/
void VulkanRenderer::reload()
/**********************************************************/
{
  m_context->waitForDeviceIdle();
  m_lightmapBaker.reset();
  VulkanSlangCompiler::instance().clearCache();
  buildGraph(m_graph->name());
  reset();
}

/**********************************************************/
bool VulkanRenderer::update(const scene::SceneResourcesManager& scene)
/**********************************************************/
{
  if (auto* denoisePass = m_graph->findPass<IDenoisePass>();
      denoisePass && denoisePass->failed())
  {
    setDenoise(false);
  }
  const bool changed = scene.requireRebuild() || scene.dirty();
  if (scene.requireRebuild())
  {
    m_context->waitForDeviceIdle();
    m_accel->clear();
    m_accel->build(scene, m_shaderManager);
  }
  else if (scene.requireAccelerationUpdate())
  {
    m_accel->updateInstances(scene, m_shaderManager);
  }
  if (m_pipelineTraits.usesShadowGeometry)
  {
    m_accel->updateShadowGeometry(scene);
  }
  return changed;
}

/**********************************************************/
std::vector<glm::vec4>
VulkanRenderer::bakeIndirectLightmap(const scene::LightmapBakeParams& params)
/**********************************************************/
{
  if (!m_lightmapBaker)
    m_lightmapBaker = std::make_unique<VulkanLightmapBaker>(
        *m_context, *m_resources, *m_accel, m_shaderManager, m_pipelineManager);
  // The bake runs before the next frame, but needs the current scene
  VkCommandBuffer cmd = m_context->startSingleTimeCmd();
  recordSceneUpdates(cmd, VulkanSceneAssetManager::kSignaledValue);
  m_context->endSingleTimeCmd(cmd);
  return m_lightmapBaker->bake(params);
}

/**********************************************************/
void VulkanRenderer::waitForIdle()
/**********************************************************/
{
  m_context->waitForDeviceIdle();
}

/**********************************************************/
size_t VulkanRenderer::availableLightmapTextures() const
/**********************************************************/
{
  return MAX_SCENE_TEXTURES - 1 - m_resources->textures().size();
}

/**********************************************************/
void VulkanRenderer::setRenderMode(const std::string& mode)
/**********************************************************/
{
  const std::string& matchedMode = m_pipelineManager.resolveMode(mode);
  const std::string& current_mode = m_graph ? m_graph->name() : "";
  if (current_mode != matchedMode)
  {
    m_context->waitForDeviceIdle();
    buildGraph(matchedMode);
    reset();
  }
}

/**********************************************************/
void VulkanRenderer::buildGraph(const std::string& name)
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  m_context->waitForDeviceIdle();
  if (m_graph)
  {
    m_graph->deinit();
  }

  // Prepare settings for the manager
  VulkanPipelineManager::BuildConfig settings{
      .context = m_context,
      .assetManager = m_resources.get(),
      .swapchainManager = m_swapchain_manager,
      .shaderManager = &m_shaderManager,
      .hiZTexture = &m_hiZTexture,
      .accel = m_accel.get(),
      .lightmapPreview = &m_lightmapPreview,
      .denoise = m_denoise,
      .imageDenoiser = m_imageDenoiser,
#ifdef PROFILE_APP
      .gpuTimer = m_gpuTimer,
#endif
  };

  m_graph = m_pipelineManager.buildGraph(settings, name);
  m_pipelineTraits = m_pipelineManager.traits(name);
  if (m_pipelineTraits.denoisesImage && !m_graph->findPass<IDenoisePass>())
  {
    m_denoise = false;  // The denoiser may not support this device
  }
  m_graph->init();
  compileGraph();

  // Tell the frame sync manager how many command buffers to allocate per
  // frame (one per pass).  The device is already idle from the call above.
  m_frameSyncManager->resizeCmdBuffers(*m_context, m_graph->numCmdBuffers());
}

/**********************************************************/
GraphFeatures VulkanRenderer::featuresFor(RenderOutput shownOutput) const
/**********************************************************/
{
  return makeGraphFeatures(m_pipelineTraits,
                           {.raster = m_rasterSettings,
                            .shadowDenoise = m_shadowDenoise,
                            .denoiseImage = m_denoise},
                           shownOutput);
}

/**********************************************************/
void VulkanRenderer::compileGraph()
/**********************************************************/
{
  m_features = featuresFor(m_shownOutput);
  m_graph->compile(m_features);
}

/**********************************************************/
void VulkanRenderer::recordSceneUpdates(VkCommandBuffer cmd,
                                        uint64_t timelineValue)
/**********************************************************/
{
  if (!m_resources->uploadsPending() && !m_accel->updatePending())
  {
    return;
  }
  m_resources->recordUploads(cmd);
  m_accel->recordUpdate(cmd, m_resources->uploadState());
  m_resources->finishUploads(timelineValue);
}

/**********************************************************/
void VulkanRenderer::updateResources(VulkanRenderContext& ctx)
/**********************************************************/
{
  m_resources->releaseFinishedUploads();
  m_accel->releaseFinished();
  recordSceneUpdates(ctx.cmdBuffer, ctx.frameNumber);

  ctx.pushValues.sceneInfoAddress = {
      .address = m_resources->update(ctx.cmdBuffer, ctx.sceneInfo)};
  ctx.pushValues.resourcesAddress = {.address =
                                         m_resources->getSceneResources()};
}

/**********************************************************/
void VulkanRenderer::render(IRenderContext& ctx)
/**********************************************************/
{
  auto& vkCtx = VulkanRenderContext::get(ctx);

  if (featuresFor(m_shownOutput) != m_features)
    compileGraph();

  // Link Core Subsystems
  vkCtx.gBuffers = m_gBuffers.get();
  vkCtx.features = m_features;
  vkCtx.shadowDenoise = m_shadowDenoise;
  vkCtx.denoiseFrame = {.frameIndex = m_accumulatedFrames,
                        .maxFrames = static_cast<uint32_t>(m_maxFrames),
                        .interval = static_cast<uint32_t>(m_denoiseInterval)};
  const VkExtent2D size = m_gBuffers->getSize();
  vkCtx.cameraJitter = computeCameraJitter(m_features.taa, vkCtx.frameNumber,
                                           {size.width, size.height});
  // The camera of the scene itself stays without jitter
  vkCtx.sceneInfo =
      withJitter(vkCtx.sceneResources->sceneInfo, vkCtx.cameraJitter);

  // Update GPU Resources (Uploads & Barriers)
  updateResources(vkCtx);

  // Configure Frame Global State (Push Constants)
  vkCtx.pushValues.renderParams = m_renderParams;
  vkCtx.pushValues.renderParams.frameIdx = m_accumulatedFrames;
  // TAA averages the noise of the rays only if it changes every frame
  if (m_features.taa)
    vkCtx.pushValues.renderParams.seed =
        static_cast<uint32_t>(vkCtx.frameNumber);
  vkCtx.pushValues.rasterParams = m_rasterParams;
  vkCtx.pushValues.screenResolution = {m_gBuffers->getSize().width,
                                       m_gBuffers->getSize().height};

  // Setup Render Targets (Swapchain)
  if (m_swapchain_manager)
  {
    const auto& swapchain = m_swapchain_manager->getSwapchain();
    vkCtx.swapchainImage = swapchain.getImage();
    vkCtx.swapchainImageView = swapchain.getImageView();
    vkCtx.screenSize = m_swapchain_manager->getWindowSize();
  }

  // Execute Render Graph
  const bool accumulates = m_pipelineTraits.accumulates;
  const bool limited = accumulates && frameLimitReached();
  m_graph->execute(ctx, limited, accumulates && m_accumulatedFrames > 0);

  if (!limited)
    m_accumulatedFrames++;
}

/**********************************************************/
void VulkanRenderer::onResize(const WindowSize& size)
/**********************************************************/
{
  m_context->waitForDeviceIdle();
  VkCommandBuffer cmd = m_context->startSingleTimeCmd();
  NVVK_CHECK(m_gBuffers->update(cmd, {size.width, size.height}));
  initHiZBuffer(cmd, {size.width, size.height});
  m_context->endSingleTimeCmd(cmd);
  reset();
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

/**********************************************************/
void VulkanRenderer::initGBuffers()
/**********************************************************/
{
  VkSampler linearSampler{};
  NVVK_CHECK(m_resources->samplerPool().acquireSampler(linearSampler));
  NVVK_DBG_NAME(linearSampler);

  nvvk::GBufferInitInfo info{
      .allocator = &m_context->getAllocator(),
      .colorFormats =
          {
              VK_FORMAT_R32G32B32A32_SFLOAT,  // [0] Linear
              VK_FORMAT_R8G8B8A8_UNORM,       // [1] ToneMapped
              VK_FORMAT_R32G32B32A32_SFLOAT,  // [2] AccumLinear
              VK_FORMAT_R32G32B32A32_SFLOAT,  // [3] Denoised
              VK_FORMAT_R32G32B32A32_SFLOAT,  // [4] Albedo (OIDN)
              VK_FORMAT_R32G32B32A32_SFLOAT,  // [5] Normal (OIDN)
              VK_FORMAT_R16G16B16A16_SFLOAT,  // [6] Unshadowed
              VK_FORMAT_R16G16B16A16_SFLOAT,  // [7] ShadowRatio
              VK_FORMAT_R16G16B16A16_SFLOAT,  // [8] SkyLight
              VK_FORMAT_R16G16B16A16_SFLOAT,  // [9] ShadowRatioScratch
              VK_FORMAT_R16G16B16A16_SFLOAT,  // [10] SkyLightScratch
              VK_FORMAT_R16G16B16A16_SFLOAT,  // [11] Antialiased
              VK_FORMAT_R16G16B16A16_SFLOAT   // [12] AntialiasedPreviousFrame
          },
      .depthFormat = nvvk::findDepthFormat(m_context->getPhysicalDevice()),
      .imageSampler = linearSampler,
      .descriptorPool = m_context->getDescriptorPool()};
  // The outputs before the depth buffer are the color images
  assert(info.colorFormats.size() == RenderOutput::DepthBuffer);

  m_gBuffers->init(info);
}

// ---------------------------------------------------------------------------
// Accessors
// ---------------------------------------------------------------------------

/**********************************************************/
int64_t VulkanRenderer::getImageDescriptor(RenderOutput output) const
/**********************************************************/
{
  // This falls back to the tone mapped image for outputs that the current mode
  // does not produce, and for the swapchain, which the UI pass renders to
  const RenderOutput shown = featuresFor(output).shownOutput;
  if (shown == RenderOutput::DepthBuffer)
  {
    if (VkDescriptorSet depth = m_gBuffers->getDepthDescriptorSet())
      return reinterpret_cast<int64_t>(depth);
    return reinterpret_cast<int64_t>(
        m_gBuffers->getDescriptorSet(RenderOutput::ToneMapped));
  }
  return reinterpret_cast<int64_t>(m_gBuffers->getDescriptorSet(shown));
}

/**********************************************************/
IToneMapper& VulkanRenderer::postProcessor() noexcept
/**********************************************************/
{
  auto* pass = m_graph->findPass<VulkanToneMapPass>();
  return *dynamic_cast<IToneMapper*>(pass);
}

/**********************************************************/
std::shared_ptr<IDeviceAssets> VulkanRenderer::deviceResources() noexcept
/**********************************************************/
{
  return m_resources;
}

// ---------------------------------------------------------------------------
// Misc
// ---------------------------------------------------------------------------

/**********************************************************/
void VulkanRenderer::saveImage(const std::filesystem::path& filename,
                               int quality) const
/**********************************************************/
{
  VkDevice device = m_context->getDevice();
  VkPhysicalDevice physicalDevice = m_context->getPhysicalDevice();
  VkImage dstImage = {};
  VkDeviceMemory dstImageMemory = {};
  VkCommandBuffer cmd = m_context->startSingleTimeCmd();

  VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
  if (filename.extension() == ".hdr")
  {
    format = VK_FORMAT_R32G32B32A32_SFLOAT;
  }

  auto srcImage = m_gBuffers->getColorImage(RenderOutput::ToneMapped);
  VkExtent2D size = m_gBuffers->getSize();
  nvvk::imageToLinear(cmd, device, physicalDevice, srcImage, size, dstImage,
                      dstImageMemory, format);

  m_context->endSingleTimeCmd(cmd);
  nvvk::saveImageToFile(device, dstImage, dstImageMemory, size, filename,
                        quality);

  // Clean up resources
  vkUnmapMemory(device, dstImageMemory);
  vkFreeMemory(device, dstImageMemory, nullptr);
  vkDestroyImage(device, dstImage, nullptr);
}

/**********************************************************/
void VulkanRenderer::initHiZBuffer(VkCommandBuffer cmd, VkExtent2D size)
/**********************************************************/
{
  destroyHiZBuffer();

  // Calculate full mip chain down to 1x1
  uint32_t mipLevels = static_cast<uint32_t>(std::floor(
                           std::log2(std::max(size.width, size.height)))) +
                       1;

  // Setup Image Info
  VkImageCreateInfo imageInfo = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  imageInfo.imageType = VK_IMAGE_TYPE_2D;
  imageInfo.format = VK_FORMAT_R32_SFLOAT;
  imageInfo.extent = {size.width, size.height, 1};
  imageInfo.mipLevels = mipLevels;
  imageInfo.arrayLayers = 1;
  imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
  imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
  imageInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                    VK_IMAGE_USAGE_TRANSFER_DST_BIT;

  // Setup Image View Info
  VkImageViewCreateInfo viewInfo = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
  viewInfo.format = imageInfo.format;
  viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  viewInfo.subresourceRange.baseMipLevel = 0;
  viewInfo.subresourceRange.levelCount = mipLevels;
  viewInfo.subresourceRange.baseArrayLayer = 0;
  viewInfo.subresourceRange.layerCount = 1;

  // Create the Image via Allocator
  NVVK_CHECK(
      m_context->getAllocator().createImage(m_hiZTexture, imageInfo, viewInfo));
  NVVK_DBG_NAME(m_hiZTexture.image);

  // Create the strictly NEAREST sampler
  VkSamplerCreateInfo samplerInfo = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  samplerInfo.magFilter = VK_FILTER_NEAREST;
  samplerInfo.minFilter = VK_FILTER_NEAREST;
  samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
  samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  samplerInfo.minLod = 0.0f;
  samplerInfo.maxLod = static_cast<float>(mipLevels);

  NVVK_CHECK(vkCreateSampler(m_context->getDevice(), &samplerInfo, nullptr,
                             &m_hiZTexture.descriptor.sampler));

  // --- Transition Layout Immediately ---
  if (cmd != VK_NULL_HANDLE)
  {
    VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = m_hiZTexture.image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = 0;
    // Using explicitly calculated mipLevels is safer than
    // VK_REMAINING_MIP_LEVELS
    barrier.subresourceRange.levelCount = mipLevels;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;

    barrier.srcStageMask = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
    barrier.srcAccessMask = 0;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT;
    barrier.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT;

    VkDependencyInfo depInfo{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    depInfo.imageMemoryBarrierCount = 1;
    depInfo.pImageMemoryBarriers = &barrier;

    vkCmdPipelineBarrier2(cmd, &depInfo);

    // Update tracking to reflect the new layout
    m_hiZTexture.descriptor.imageLayout =
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  }
  else
  {
    m_hiZTexture.descriptor.imageLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  }
}

/**********************************************************/
void VulkanRenderer::destroyHiZBuffer()
/**********************************************************/
{
  if (m_hiZTexture.image != VK_NULL_HANDLE)
  {
    vkDestroySampler(m_context->getDevice(), m_hiZTexture.descriptor.sampler,
                     nullptr);
    m_context->getAllocator().destroyImage(m_hiZTexture);
    m_hiZTexture = {};
  }
}

/**********************************************************/
std::vector<std::string> VulkanRenderer::getAvaliableModes() const
/**********************************************************/
{
  return m_pipelineManager.getAvailableGraphs();
}

/**********************************************************/
std::string VulkanRenderer::getCurrentMode() const
/**********************************************************/
{
  assert(m_graph);
  return m_graph->name();
}

/**********************************************************/
void VulkanRenderer::setDenoise(bool value)
/**********************************************************/
{
  if (value == m_denoise)
  {
    return;
  }

  m_denoise = value;
  reload();
}

/**********************************************************/
void VulkanRenderer::setImageDenoiser(ImageDenoiser denoiser)
/**********************************************************/
{
  if (denoiser == m_imageDenoiser)
  {
    return;
  }

  m_imageDenoiser = denoiser;
  if (m_denoise && m_pipelineTraits.denoisesImage)
  {
    buildGraph(m_graph->name());
    reset();
  }
}

/**********************************************************/
void VulkanRenderer::updateLightmapPreview(
    const scene::LightmapController& lightmaps)
/**********************************************************/
{
  if (m_lightmapPreviewRevision == lightmaps.preparedUvsRevision())
    return;
  const auto* prepared = lightmaps.preparedUvs();
  if (!prepared)
    return;

  m_context->waitForDeviceIdle();
  for (const auto& [id, mesh] : m_lightmapPreview.meshes)
    m_resources->destroyBuffer(mesh.buffer.id);
  m_lightmapPreview.meshes.clear();
  m_lightmapPreviewRevision.reset();

  m_resources->beginUploading();
  try
  {
    for (const auto& [id, mesh] : prepared->meshes)
    {
      if (mesh.payload.primitives.size() != 1)
        throw std::runtime_error("Invalid lightmap preview mesh payload");
      auto buffer = m_resources->upload(mesh.payload.rawBuffer);
      if (!buffer.isValid())
        throw std::runtime_error("Could not upload lightmap preview mesh");
      m_lightmapPreview.meshes.emplace(
          id, LightmapPreviewMesh{buffer, mesh.payload.primitives.front(),
                                  mesh.uv.width, mesh.uv.height});
    }
  }
  catch (...)
  {
    m_resources->endUploading();
    for (const auto& [id, mesh] : m_lightmapPreview.meshes)
      m_resources->destroyBuffer(mesh.buffer.id);
    m_lightmapPreview.meshes.clear();
    throw;
  }
  m_resources->endUploading();
  m_lightmapPreviewRevision = lightmaps.preparedUvsRevision();
}

}  // namespace vkb
