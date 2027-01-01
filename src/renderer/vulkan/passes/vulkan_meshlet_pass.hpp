#pragma once

#include <volk/volk.h>

#include <memory>

#include "renderer/interfaces/render_pass_interface.hpp"
#include "renderer/vulkan/passes/fragment_statistics.hpp"

#ifdef PROFILE_APP
#include "nvvk/profiler_vk.hpp"
#endif

namespace vkb
{
class VulkanContextManager;
class VulkanMeshletDrawer;

// Lights the meshlets. Needs the depth buffer from VulkanMeshletDepthPrepass.
class VulkanMeshletPass final : public IRenderPass
{
public:
  VulkanMeshletPass(VulkanContextManager* context,
                    std::shared_ptr<const VulkanMeshletDrawer> meshlets);

  void init() override;
  void deinit() override;
  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override { return "Meshlet"; }
#ifdef PROFILE_APP
  void setGpuTimer(nvvk::ProfilerGpuTimer* t) override { m_gpuTimer = t; }
#endif

private:
  FragmentStatistics m_fragmentStatistics;
  VulkanContextManager* m_context = nullptr;
  std::shared_ptr<const VulkanMeshletDrawer> m_meshlets;
  VkShaderEXT m_fragmentShader{};
  VkShaderEXT m_splitFragmentShader{};
  VkShaderEXT m_cutoutShader{};
  VkShaderEXT m_splitCutoutShader{};
#ifdef PROFILE_APP
  nvvk::ProfilerGpuTimer* m_gpuTimer = nullptr;
#endif
};
}  // namespace vkb
