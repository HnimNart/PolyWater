#pragma once

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <nvvk/resources.hpp>

#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_swapchain_render_manager.hpp"
#include "image_denoiser.hpp"
#include "interfaces/render_graph_interface.hpp"
#include "pipeline_traits.hpp"
#include "shader_manager.hpp"
#include "vulkan_acceleration_structures.hpp"
#include "vulkan_scene_asset_manager.hpp"

#ifdef PROFILE_APP
#include "nvvk/profiler_vk.hpp"
#endif

namespace vkb
{

class LightmapPreview;
struct LightmapBakePassState;

class VulkanPipelineManager
{
public:
  struct BuildConfig
  {
    VulkanContextManager* context;
    VulkanSceneAssetManager* assetManager;
    VulkanSwapchainRenderManager* swapchainManager;
    ShaderManager* shaderManager;
    nvvk::Image* hiZTexture;
    VulkanAccelerationStructures* accel;
    const LightmapPreview* lightmapPreview;
    bool denoise;
    ImageDenoiser imageDenoiser;
#ifdef PROFILE_APP
    nvvk::ProfilerGpuTimer* gpuTimer = nullptr;
#endif
  };

  // Define the signature for functions that build render graphs
  using PipelineFactoryFunc =
      std::function<std::unique_ptr<RenderGraph>(const BuildConfig&)>;

  VulkanPipelineManager();

  /**
   * @brief Registers a new pipeline layout under a string identifier.
   * @param mode The string identifier (e.g., "Raster")
   * @param traits What the pipeline can do
   * @param factory The lambda or function that constructs the graph
   */
  void registerPipeline(const std::string& mode, const PipelineTraits& traits,
                        PipelineFactoryFunc factory);

  // The mode must be registered
  const PipelineTraits& traits(const std::string& mode) const;

  /**
   * @brief Factory method to create a fully configured RenderGraph
   * @param mode The string identifier (e.g., "Raster", "Meshlet",
   * "PathTracing")
   */
  std::unique_ptr<RenderGraph> buildGraph(const BuildConfig& settings,
                                          const std::string& mode) const;
  std::unique_ptr<RenderGraph> buildLightmapBakeGraph(
      std::shared_ptr<LightmapBakePassState> state) const;

  /**
   * @brief Returns a list of all currently registered pipeline names.
   */
  const std::vector<std::string>& getAvailableGraphs() const;

  /**
   * @brief Prints a list of all currently registered pipeline names.
   * @note Throws after printing
   */
  void logAvailableGraphs(const std::string& mode) const;

private:
  struct Pipeline
  {
    PipelineTraits traits;
    PipelineFactoryFunc factory;
  };
  std::unordered_map<std::string, Pipeline> m_registry;
  std::vector<std::string> m_availableGraphsCache;
};
}  // namespace vkb
