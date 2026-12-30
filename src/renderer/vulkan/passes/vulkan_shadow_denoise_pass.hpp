#pragma once

#include <volk/volk.h>

#include <nvvk/descriptors.hpp>

#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "renderer/interfaces/render_graph_interface.hpp"

#ifdef PROFILE_APP
#include "nvvk/profiler_vk.hpp"
#endif

namespace vkb
{

class VulkanShadowDenoisePass final : public IRenderPass
{
public:
  explicit VulkanShadowDenoisePass(VulkanContextManager* contextManager);
  ~VulkanShadowDenoisePass() override = default;

  void init() override;
  bool isEnabled(const GraphFeatures& features) const override
  {
    return features.shadowDenoise;
  }
  void deinit() override;

  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override { return "ShadowDenoise"; }

#ifdef PROFILE_APP
  void setGpuTimer(nvvk::ProfilerGpuTimer* t) override { m_gpuTimer = t; }
#endif

private:
  void createDescriptorLayout();
  void createComputePipeline();

  VulkanContextManager* m_contextManager{nullptr};

  VkPipelineLayout m_pipelineLayout{VK_NULL_HANDLE};
  VkPipeline m_pipeline{VK_NULL_HANDLE};
  nvvk::DescriptorPack m_descPack;

#ifdef PROFILE_APP
  nvvk::ProfilerGpuTimer* m_gpuTimer = nullptr;
#endif
};

}  // namespace vkb
