#pragma once

#include <volk/volk.h>

#include <memory>

#include "renderer/interfaces/render_pass_interface.hpp"

#ifdef PROFILE_APP
#include "nvvk/profiler_vk.hpp"
#endif

namespace vkb
{
class VulkanMeshletDrawer;

// Draws the depth of the meshlets that were visible in the previous frame, from
// the current camera. The Hi-Z pyramid is built from it, so that the lighting
// pass can cull all meshlets against the current frame. Without the depth
// prepass setting it only clears the depth, and nothing is culled as hidden.
class VulkanMeshletDepthPrepass final : public IRenderPass
{
public:
  explicit VulkanMeshletDepthPrepass(
      std::shared_ptr<const VulkanMeshletDrawer> meshlets) :
      m_meshlets(std::move(meshlets))
  {
  }

  void init() override {}
  void deinit() override {}
  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override { return "Depth Prepass"; }
#ifdef PROFILE_APP
  void setGpuTimer(nvvk::ProfilerGpuTimer* t) override { m_gpuTimer = t; }
#endif

private:
  std::shared_ptr<const VulkanMeshletDrawer> m_meshlets;
#ifdef PROFILE_APP
  nvvk::ProfilerGpuTimer* m_gpuTimer = nullptr;
#endif
};
}  // namespace vkb
