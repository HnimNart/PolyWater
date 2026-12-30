#pragma once

#include <volk/volk.h>

#include <memory>
#include <string>

#ifdef None
#undef None
#endif
#include <OpenImageDenoise/oidn.hpp>
#include <nvvk/gbuffers.hpp>

#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "renderer/denoise_schedule.hpp"
#include "renderer/interfaces/render_graph_interface.hpp"

#ifdef PROFILE_APP
#include "nvvk/profiler_vk.hpp"
#endif

// ---------------------------------------------------------------------------
// OIDNDenoisePass
//
// GPU-side AI denoiser using Intel Open Image Denoise (OIDN) v2.5+.
//
// The pass reads the noisy Linear colour buffer together with the first-hit
// Albedo and Normal G-buffers produced by RayTracePass, runs the OIDN "RT"
// beauty filter on the GPU that Vulkan renders with, and writes the result to
// the Denoised G-buffer.
//
// Execution model
// ---------------
// Vulkan and OIDN share the buffers and one timeline semaphore, so the CPU
// only queues work and never waits for it:
//  1. The render-graph inserts barriers transitioning the three input images
//     to TRANSFER_SRC and the output image to TRANSFER_DST, then calls
//     execute() on this pass's dedicated command buffer.
//  2. execute() records the copies of the three inputs to the shared buffers,
//     and submits this command buffer plus all previously finished ones. The
//     submit waits for the previous denoise, and signals N.
//  3. OIDN is told to wait for N, run the filter and signal N+1.
//  4. The frame continues in VulkanRenderContext::resumeCmdBuffer, starting
//     with the copy from the shared output buffer to the Denoised G-buffer.
//     The final submit of the frame waits for N+1.
//
// Steps 2-4 only run on the frames DenoiseSchedule picks. The other frames just
// copy the last OIDN output to the Denoised G-buffer.
//
// The shared buffers may only be freed when both sides are done with them, see
// waitForSharedWork().
// ---------------------------------------------------------------------------
namespace vkb
{

class OIDNDenoisePass final : public IRenderPass
{
public:
  /**
   * @brief Creates the pass if OIDN can share memory and semaphores with
   * Vulkan.
   * @return The pass, or nullptr (after logging why) if denoising is not
   *         possible on this device.
   */
  static std::unique_ptr<OIDNDenoisePass>
  create(VulkanContextManager* contextManager);

  void init() override {}
  void deinit() override;
  void setup(PassBuilder& builder) override;
  void execute(IRenderContext& ctx) override;
  std::string_view name() const override { return "OIDNDenoise"; }

  // Call before each execute()
  void setFrame(const DenoiseSchedule::Frame& frame) { m_frame = frame; }

  // True after an error while running. The pass then only passes the noisy
  // image on, and should be removed from the graph.
  bool failed() const { return m_failed; }
#ifdef PROFILE_APP
  void setGpuTimer(nvvk::ProfilerGpuTimer* t) override { m_gpuTimer = t; }
#endif

private:
  explicit OIDNDenoisePass(VulkanContextManager* contextManager);

  // -----------------------------------------------------------------------
  // Internal types
  // -----------------------------------------------------------------------
  struct SharedBuffer
  {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    oidn::BufferRef oidnBuf;
  };

  // -----------------------------------------------------------------------
  // Helpers
  // -----------------------------------------------------------------------
  // These return why they failed, or an empty string on success
  [[nodiscard]] std::string createOidnDevice();
  [[nodiscard]] std::string checkSharingSupport();
  [[nodiscard]] std::string createSharedSemaphore();
  [[nodiscard]] std::string createBuffers(VkExtent2D size);
  [[nodiscard]] std::string createSharedBuffer(size_t byteSize,
                                               VkBufferUsageFlags usage,
                                               SharedBuffer& buf);
  [[nodiscard]] std::string rebuildFilter(VkExtent2D size);
  [[nodiscard]] std::string takeOidnError();

  void fail(const std::string& reason);
  void waitForSharedWork();
  void destroyBuffers();
  void destroyBuffer(SharedBuffer& buf);

  void copyInputs(VkCommandBuffer cmd, const nvvk::GBuffer* gBuffers,
                  VkExtent2D size);
  void submitInputs(VulkanRenderContext& ctx, uint64_t signalValue);
  VkCommandBuffer resumeFrame(VulkanRenderContext& ctx);
  void acquireOutput(VkCommandBuffer cmd);
  void copyOutputToDenoised(VkCommandBuffer cmd, const nvvk::GBuffer* gBuffers,
                            VkExtent2D size);
  void copyLinearToDenoised(VkCommandBuffer cmd, const nvvk::GBuffer* gBuffers,
                            VkExtent2D size);

  // -----------------------------------------------------------------------
  // Members
  // -----------------------------------------------------------------------
  VulkanContextManager* m_contextManager = nullptr;

  oidn::DeviceRef m_oidnDevice;
  oidn::FilterRef m_filter;
  bool m_failed = false;

  // Timeline semaphore shared with OIDN. Vulkan signals the odd values and OIDN
  // the even ones; m_timelineValue is the last one that will be signalled.
  VkSemaphore m_semaphore = VK_NULL_HANDLE;
  oidn::SemaphoreRef m_oidnSemaphore;
  uint64_t m_timelineValue = 0;

  bool m_dedicatedMemory = false;  // The driver only exports dedicated memory

  SharedBuffer m_colorBuf;   // OIDN input  – noisy colour (Linear)
  SharedBuffer m_albedoBuf;  // OIDN input  – first-hit albedo
  SharedBuffer m_normalBuf;  // OIDN input  – first-hit normal
  SharedBuffer m_outputBuf;  // OIDN output – denoised colour → Denoised

  DenoiseSchedule m_schedule;
  DenoiseSchedule::Frame m_frame;

  VkExtent2D m_size{};
#ifdef PROFILE_APP
  nvvk::ProfilerGpuTimer* m_gpuTimer = nullptr;
#endif
};
}  // namespace vkb
