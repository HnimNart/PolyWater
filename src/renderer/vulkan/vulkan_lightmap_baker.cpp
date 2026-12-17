#include "vulkan_lightmap_baker.hpp"

#include <vector>

#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "interfaces/render_graph_interface.hpp"
#include "renderer/vulkan/passes/vulkan_lightmap_bake_pass.hpp"
#include "renderer/vulkan/passes/vulkan_ray_trace_pass.hpp"
#include "vulkan_pipeline_manager.hpp"
#include "vulkan_scene_asset_manager.hpp"

namespace vkb
{
/**********************************************************/
VulkanLightmapBaker::VulkanLightmapBaker(
    VulkanContextManager& context, VulkanSceneAssetManager& assets,
    VulkanAccelerationStructures& acceleration, ShaderManager& shaderManager,
    VulkanPipelineManager& pipelineManager) :
    m_context(context), m_assets(assets), m_acceleration(acceleration),
    m_shaderManager(shaderManager), m_pipelineManager(pipelineManager)
/**********************************************************/
{
}

/**********************************************************/
VulkanLightmapBaker::~VulkanLightmapBaker()
/**********************************************************/
{
  if (m_rayTracePass)
  {
    m_context.waitForDeviceIdle();
    m_rayTracePass->deinit();
  }
}
/**********************************************************/

/**********************************************************/
std::vector<glm::vec4>
VulkanLightmapBaker::bake(const scene::LightmapBakeParams& params)
/**********************************************************/
{
  m_context.waitForDeviceIdle();
  if (!m_rayTracePass)
  {
    m_rayTracePass = std::make_unique<VulkanRayTracePass>(
        &m_context, m_assets.getDesriptorPack(), &m_shaderManager,
        &m_acceleration, RayTraceShaderNames{.raygen = "Lightmap Bake"});
    try
    {
      m_rayTracePass->init();
    }
    catch (...)
    {
      m_rayTracePass->deinit();
      m_rayTracePass.reset();
      throw;
    }
  }
  std::vector<glm::vec4> result;
  auto state = LightmapBakePass::createState(m_context, m_assets,
                                             *m_rayTracePass, params, result);
  auto graph = m_pipelineManager.buildLightmapBakeGraph(state);
  LightmapBakeGraphContext graphContext(state);
  try
  {
    graph->init();
    graph->compile();
    graph->execute(graphContext);
  }
  catch (...)
  {
    graph->deinit();
    throw;
  }
  graph->deinit();
  return result;
}
}  // namespace vkb
