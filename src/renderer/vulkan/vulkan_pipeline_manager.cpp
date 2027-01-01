#include "vulkan_pipeline_manager.hpp"

#include <algorithm>
#include <memory>
#include <stdexcept>

#include "core/string_utils.hpp"
#include "renderer/vulkan/passes/vulkan_depth_prepass.hpp"
#include "renderer/vulkan/passes/vulkan_lightmap_preview_pass.hpp"
#include "renderer/vulkan/passes/vulkan_meshlet_depth_prepass.hpp"
#include "renderer/vulkan/passes/vulkan_meshlet_pass.hpp"
#include "renderer/vulkan/passes/vulkan_mip_reduction_pass.hpp"
#include "renderer/vulkan/passes/vulkan_raster_pass.hpp"
#include "renderer/vulkan/passes/vulkan_ray_trace_pass.hpp"
#include "renderer/vulkan/passes/vulkan_shadow_denoise_pass.hpp"
#include "renderer/vulkan/passes/vulkan_sky_pass.hpp"
#include "renderer/vulkan/passes/vulkan_taa_pass.hpp"
#include "renderer/vulkan/passes/vulkan_tone_map_pass.hpp"
#include "renderer/vulkan/passes/vulkan_ui_pass.hpp"
#include "renderer/vulkan/passes/vulkan_lightmap_bake_pass.hpp"
#include "renderer/vulkan/vulkan_denoiser_factory.hpp"
#include "renderer/vulkan/vulkan_meshlet_drawer.hpp"

namespace vkb
{

namespace
{
// Raster and Meshlet only differ in how they draw the geometry
constexpr PipelineTraits kRasterTraits{
    .splitsLighting = true, .writesDepth = true, .usesShadowGeometry = true};
}  // namespace

/**********************************************************/
VulkanPipelineManager::VulkanPipelineManager()
/**********************************************************/
{
  // ---------------------------------------------------------
  // Raster Pipeline
  // ---------------------------------------------------------
  registerPipeline(
      "Raster",
      kRasterTraits,
      [](const BuildConfig& settings)
      {

#ifdef PROFILE_APP
        auto graph = std::make_unique<RenderGraph>("Raster", settings.gpuTimer);
#else
        auto graph = std::make_unique<RenderGraph>("Raster");
#endif
        auto& descriptorPack = settings.assetManager->getDesriptorPack();

        graph->addPass(
            std::make_unique<VulkanSkyPass>(settings.context, descriptorPack));
        graph->addPass(std::make_unique<VulkanDepthPrepass>(
            settings.context, settings.assetManager));
        graph->addPass(std::make_unique<VulkanRasterPass>(
            settings.context, descriptorPack, settings.assetManager,
            settings.accel));
        graph->addPass(
            std::make_unique<VulkanShadowDenoisePass>(settings.context));
        graph->addPass(std::make_unique<VulkanTaaPass>(settings.context));
        graph->addPass(std::make_unique<VulkanLightmapPreviewPass>(
            settings.context, settings.assetManager, settings.lightmapPreview));
        graph->addPass(std::make_unique<VulkanToneMapPass>(settings.context));

        if (settings.swapchainManager)
        {
          graph->addPass(std::make_unique<VulkanUIPass>(
              settings.swapchainManager->getUICallback()));
        }
        return graph;
      });

  // ---------------------------------------------------------
  // Meshlet Pipeline
  // ---------------------------------------------------------
  registerPipeline(
      "Meshlet",
      kRasterTraits,
      [](const BuildConfig& settings)
      {

#ifdef PROFILE_APP
        auto graph =
            std::make_unique<RenderGraph>("Meshlet", settings.gpuTimer);
#else
        auto graph = std::make_unique<RenderGraph>("Meshlet");
#endif
        graph->addPass(std::make_unique<VulkanSkyPass>(
            settings.context, settings.assetManager->getDesriptorPack()));
        auto meshlets = std::make_shared<VulkanMeshletDrawer>(
            settings.context, settings.assetManager, settings.hiZTexture,
            settings.accel);
        graph->addPass(std::make_unique<VulkanMeshletDepthPrepass>(meshlets));
        graph->addPass(std::make_unique<VulkanMipReductionPass>(
            settings.context, settings.hiZTexture));
        graph->addPass(
            std::make_unique<VulkanMeshletPass>(settings.context, meshlets));
        graph->addPass(
            std::make_unique<VulkanShadowDenoisePass>(settings.context));
        graph->addPass(std::make_unique<VulkanTaaPass>(settings.context));
        graph->addPass(std::make_unique<VulkanLightmapPreviewPass>(
            settings.context, settings.assetManager, settings.lightmapPreview));
        graph->addPass(std::make_unique<VulkanToneMapPass>(settings.context));

        if (settings.swapchainManager)
        {
          graph->addPass(std::make_unique<VulkanUIPass>(
              settings.swapchainManager->getUICallback()));
        }
        return graph;
      });

  registerPipeline(
      "PathTracing",
      {.accumulates = true, .denoisesImage = true},
      [](const BuildConfig& settings)
      {

#ifdef PROFILE_APP
        auto graph =
            std::make_unique<RenderGraph>("PathTracing", settings.gpuTimer);
#else
        auto graph = std::make_unique<RenderGraph>("PathTracing");
#endif
        auto& descriptorPack = settings.assetManager->getDesriptorPack();

        graph->addPass(std::make_unique<VulkanRayTracePass>(
            settings.context, descriptorPack, settings.shaderManager,
            settings.accel, RayTraceShaderNames{.raygen = "Path Tracing"}));

        if (settings.denoise)
        {
          if (auto denoisePass =
                  createDenoisePass(settings.imageDenoiser, settings.context))
          {
            graph->addPass(std::move(denoisePass));
          }
        }

        graph->addPass(std::make_unique<VulkanToneMapPass>(settings.context));

        if (settings.swapchainManager)
        {
          graph->addPass(std::make_unique<VulkanUIPass>(
              settings.swapchainManager->getUICallback()));
        }

        return graph;
      });
}

/**********************************************************/
std::unique_ptr<RenderGraph> VulkanPipelineManager::buildLightmapBakeGraph(
    std::shared_ptr<LightmapBakePassState> state) const
/**********************************************************/
{
#ifdef PROFILE_APP
  auto graph = std::make_unique<RenderGraph>("LightmapBake", nullptr);
#else
  auto graph = std::make_unique<RenderGraph>("LightmapBake");
#endif
  graph->addPass(std::make_unique<PrepareLightmapBakePass>(state));
  graph->addPass(std::make_unique<UploadLightmapSurfacePass>(state));
  graph->addPass(std::make_unique<TraceLightmapRaysPass>(state));
  graph->addPass(std::make_unique<ReadbackLightmapPass>(state));
  return graph;
}

/**********************************************************/
void VulkanPipelineManager::registerPipeline(const std::string& mode,
                                             const PipelineTraits& traits,
                                             PipelineFactoryFunc factory)
/**********************************************************/
{
  // Optional: Warn if overwriting an existing pipeline
  if (m_registry.find((mode)) != m_registry.end())
  {
    LOGW("Pipeline %s already registred; overwriting", mode.c_str());
  }
  m_registry[mode] = {traits, std::move(factory)};

  // Update the cache immediately
  m_availableGraphsCache.clear();
  m_availableGraphsCache.reserve(m_registry.size());

  for (const auto& [name, _] : m_registry)
  {
    m_availableGraphsCache.push_back(name);
  }

  std::sort(m_availableGraphsCache.begin(), m_availableGraphsCache.end());
}

/**********************************************************/
std::unique_ptr<RenderGraph>
VulkanPipelineManager::buildGraph(const BuildConfig& settings,
                                  const std::string& mode) const
/**********************************************************/
{
  // Call the registered factory function to build the graph
  return m_registry.at(mode).factory(settings);
}

/**********************************************************/
const PipelineTraits&
VulkanPipelineManager::traits(const std::string& mode) const
/**********************************************************/
{
  return m_registry.at(mode).traits;
}

/**********************************************************/
const std::vector<std::string>&
VulkanPipelineManager::getAvailableGraphs() const
/**********************************************************/
{
  return m_availableGraphsCache;
}

/**********************************************************/
const std::string&
VulkanPipelineManager::resolveMode(const std::string& mode) const
/**********************************************************/
{
  std::string available;
  for (const std::string& name : m_availableGraphsCache)
  {
    if (core::equalsIgnoreCase(name, mode))
    {
      return name;
    }
    available += (available.empty() ? "" : ", ") + name;
  }
  throw std::runtime_error("Unknown render mode '" + mode +
                           "'. Available modes: " + available);
}

}  // namespace vkb
