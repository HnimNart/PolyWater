#pragma once

#include <volk/volk.h>

#include "renderer/interfaces/render_pass_interface.hpp"

#ifdef PROFILE_APP
#include "nvvk/profiler_vk.hpp"
#endif

namespace vkb
{
class VulkanContextManager;
class VulkanSceneAssetManager;

class VulkanDepthPrepass final : public IRenderPass
{
public:
  VulkanDepthPrepass(VulkanContextManager* context,
                     const VulkanSceneAssetManager* assets) :
      m_context(context), m_assets(assets)
  {
  }

  void init() override;
  bool isEnabled(const GraphFeatures& features) const override
  {
    return features.depthPrepass;
  }
  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  void deinit() override;
  std::string_view name() const override { return "Depth Prepass"; }
#ifdef PROFILE_APP
  void setGpuTimer(nvvk::ProfilerGpuTimer* t) override { m_gpuTimer = t; }
#endif

private:
  VulkanContextManager* m_context;
  const VulkanSceneAssetManager* m_assets;
  VkPipelineLayout m_layout{};
  VkShaderEXT m_vertexShader{};
#ifdef PROFILE_APP
  nvvk::ProfilerGpuTimer* m_gpuTimer = nullptr;
#endif
};
}  // namespace vkb
