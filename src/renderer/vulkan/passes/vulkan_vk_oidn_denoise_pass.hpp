#pragma once

#include <vk_oidn/vk_oidn.h>
#include <volk/volk.h>

#include <memory>
#include <string>

#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "renderer/interfaces/denoise_pass_interface.hpp"

#ifdef PROFILE_APP
#include "nvvk/profiler_vk.hpp"
#endif

// ---------------------------------------------------------------------------
// VkOidnDenoisePass
//
// AI denoiser that runs Intel Open Image Denoise (OIDN) as Vulkan compute
// shaders, with the vk_oidn library.
//
// The pass reads the noisy Linear color image together with the first-hit
// Albedo and Normal images of the ray tracing pass, and writes the Denoised
// image. It works on the images directly and records everything into the
// command buffer of the frame.
//
// It only denoises in the frames that DenoiseSchedule picks. In the other
// frames, the Denoised image keeps the last result.
// ---------------------------------------------------------------------------
namespace vkb
{

class VkOidnDenoisePass final : public IDenoisePass
{
public:
  /**
   * @brief Creates the pass if the device supports the denoiser.
   * @return The pass, or nullptr after logging why there is none.
   */
  static std::unique_ptr<VkOidnDenoisePass>
  create(VulkanContextManager* contextManager);

  void init() override {}
  void deinit() override;
  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override { return "VkOidnDenoise"; }

#ifdef PROFILE_APP
  void setGpuTimer(nvvk::ProfilerGpuTimer* t) override { m_gpuTimer = t; }
#endif

private:
  VkOidnDenoisePass(VulkanContextManager* contextManager,
                    std::unique_ptr<vkoidn::Context> context);

  vkoidn::Result createDenoiser(VkCommandBuffer cmd, VkExtent2D size);
  vkoidn::Result denoise(VkCommandBuffer cmd, const nvvk::GBuffer& gBuffers);
  void prepareOutput(VkCommandBuffer cmd, VkImage image, bool keepContents);
  void copyLinearToDenoised(VkCommandBuffer cmd, const nvvk::GBuffer& gBuffers);

  VulkanContextManager* m_contextManager = nullptr;

  // The context must outlive the denoiser
  std::unique_ptr<vkoidn::Context> m_context;
  std::unique_ptr<vkoidn::Denoiser> m_denoiser;
  VkExtent2D m_size{};  // That the denoiser was created for

#ifdef PROFILE_APP
  nvvk::ProfilerGpuTimer* m_gpuTimer = nullptr;
#endif
};
}  // namespace vkb
