#pragma once

#include <volk/volk.h>

#include <nvvk/descriptors.hpp>

#include "renderer/vulkan/passes/fragment_statistics.hpp"
#include "vulkan_scene_asset_manager.hpp"
#include "renderer/interfaces/render_graph_interface.hpp"

#ifdef PROFILE_APP
#include "nvvk/profiler_vk.hpp"
#endif

// Forward declarations
namespace nvvk
{
class GBuffer;
}
namespace core
{
class CameraManipulator;
}
namespace shaderio
{
struct PushConstant;
}

namespace vkb
{
class VulkanAccelerationStructures;

class VulkanRasterPass final : public IRenderPass
{
public:
  VulkanRasterPass(VulkanContextManager* contextManager,
                   const nvvk::DescriptorPack& descPack,
                   const VulkanSceneAssetManager* assetManager,
                   const VulkanAccelerationStructures* accel = nullptr);
  ~VulkanRasterPass() = default;

  void init() override;
  void deinit() override;

  void setup(PassBuilder& builder) override;

  // Raster //
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override { return "Raster"; }
#ifdef PROFILE_APP
  void setGpuTimer(nvvk::ProfilerGpuTimer* t) override { m_gpuTimer = t; }
#endif
  void reload();
  void resize(VkCommandBuffer cmd, VkExtent2D size);

  const nvvk::GBuffer& gbuffer() const;

private:
  void createPipelineLayout(VkDevice device);
  void clearShaders();
  void compileShaders();

  FragmentStatistics m_fragmentStatistics;
  VulkanContextManager* m_context_manager = nullptr;
  const VulkanSceneAssetManager* m_assetManager = nullptr;
  const VulkanAccelerationStructures* m_accel = nullptr;
  const nvvk::DescriptorPack& m_descPack;
  nvvk::DescriptorPack m_passDescPack;
  VkPipelineLayout m_pipelineLayout{};

  VkShaderEXT m_vertexShader{};
  VkShaderEXT m_fragmentShader{};
#ifdef PROFILE_APP
  nvvk::ProfilerGpuTimer* m_gpuTimer = nullptr;
#endif
};
}  // namespace vkb
