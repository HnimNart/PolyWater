#pragma once

#include <volk/volk.h>

#include <glm/glm.hpp>
#include <nvvk/descriptors.hpp>

#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "renderer/interfaces/render_graph_interface.hpp"

#ifdef PROFILE_APP
#include "nvvk/profiler_vk.hpp"
#endif

namespace vkb
{

class VulkanRenderContext;

// Temporal anti-aliasing. The renderer shifts the image by less than a pixel in
// every frame, and this pass blends each frame with the earlier ones.
class VulkanTaaPass final : public IRenderPass
{
public:
  explicit VulkanTaaPass(VulkanContextManager* contextManager);
  ~VulkanTaaPass() override = default;

  void init() override;
  bool isEnabled(const GraphFeatures& features) const override
  {
    return features.taa;
  }
  void deinit() override;

  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override { return "TAA"; }

#ifdef PROFILE_APP
  void setGpuTimer(nvvk::ProfilerGpuTimer* t) override { m_gpuTimer = t; }
#endif

private:
  void createDescriptorLayout();
  void createComputePipeline();
  void copyToPreviousFrame(const VulkanRenderContext& ctx) const;

  VulkanContextManager* m_contextManager{nullptr};

  VkPipelineLayout m_pipelineLayout{VK_NULL_HANDLE};
  VkPipeline m_pipeline{VK_NULL_HANDLE};
  nvvk::DescriptorPack m_descPack;

  // Of the last frame that is in the history
  glm::dmat4 m_previousViewProj{1.0};
  uint64_t m_previousFrame = 0;
  VkExtent2D m_previousSize{};

#ifdef PROFILE_APP
  nvvk::ProfilerGpuTimer* m_gpuTimer = nullptr;
#endif
};

}  // namespace vkb
