#include "vulkan_oidn_denoise_pass.hpp"

#include <array>
#include <cstring>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "core/logger.hpp"
#include "nvvk/check_error.hpp"
#include "nvvk/debug_util.hpp"

namespace
{

// ---------------------------------------------------------------------------
// Handles for sharing objects between Vulkan and OIDN
// ---------------------------------------------------------------------------
#ifdef _WIN32
using ShareHandle = HANDLE;
constexpr ShareHandle kNoHandle = nullptr;
constexpr const char* kMemoryExtension =
    VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME;
constexpr const char* kSemaphoreExtension =
    VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME;
constexpr VkExternalMemoryHandleTypeFlagBits kVkMemoryType =
    VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
constexpr VkExternalSemaphoreHandleTypeFlagBits kVkSemaphoreType =
    VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
constexpr auto kOidnMemoryType = oidn::ExternalMemoryTypeFlag::OpaqueWin32;
constexpr auto kOidnSemaphoreType =
    oidn::ExternalSemaphoreTypeFlag::TimelineSemaphoreWin32;
#else
using ShareHandle = int;
constexpr ShareHandle kNoHandle = -1;
constexpr const char* kMemoryExtension =
    VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME;
constexpr const char* kSemaphoreExtension =
    VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME;
constexpr VkExternalMemoryHandleTypeFlagBits kVkMemoryType =
    VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
constexpr VkExternalSemaphoreHandleTypeFlagBits kVkSemaphoreType =
    VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
constexpr auto kOidnMemoryType = oidn::ExternalMemoryTypeFlag::OpaqueFD;
constexpr auto kOidnSemaphoreType =
    oidn::ExternalSemaphoreTypeFlag::TimelineSemaphoreFD;
#endif

// Pixel stride in bytes for VK_FORMAT_R32G32B32A32_SFLOAT.
constexpr VkDeviceSize kBytesPerPixel = 4 * sizeof(float);

constexpr VkBufferUsageFlags kInputUsage =
    VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
constexpr VkBufferUsageFlags kOutputUsage =
    VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

/**********************************************************/
ShareHandle exportMemory(VkDevice device, VkDeviceMemory memory)
/**********************************************************/
{
  ShareHandle handle = kNoHandle;
#ifdef _WIN32
  const VkMemoryGetWin32HandleInfoKHR info{
      .sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR,
      .memory = memory,
      .handleType = kVkMemoryType};
  NVVK_CHECK(vkGetMemoryWin32HandleKHR(device, &info, &handle));
#else
  const VkMemoryGetFdInfoKHR info{.sType =
                                      VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR,
                                  .memory = memory,
                                  .handleType = kVkMemoryType};
  NVVK_CHECK(vkGetMemoryFdKHR(device, &info, &handle));
#endif
  return handle;
}

/**********************************************************/
ShareHandle exportSemaphore(VkDevice device, VkSemaphore semaphore)
/**********************************************************/
{
  ShareHandle handle = kNoHandle;
#ifdef _WIN32
  const VkSemaphoreGetWin32HandleInfoKHR info{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR,
      .semaphore = semaphore,
      .handleType = kVkSemaphoreType};
  NVVK_CHECK(vkGetSemaphoreWin32HandleKHR(device, &info, &handle));
#else
  const VkSemaphoreGetFdInfoKHR info{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR,
      .semaphore = semaphore,
      .handleType = kVkSemaphoreType};
  NVVK_CHECK(vkGetSemaphoreFdKHR(device, &info, &handle));
#endif
  return handle;
}

/**********************************************************/
void closeAfterImport(ShareHandle handle, [[maybe_unused]] bool imported)
/**********************************************************/
{
#ifdef _WIN32
  CloseHandle(handle);  // The import does not take the handle over
#else
  if (!imported)
  {
    close(handle);  // Otherwise the file descriptor now belongs to OIDN
  }
#endif
}

/**********************************************************/
uint32_t findDeviceLocalMemory(VkPhysicalDevice physicalDevice,
                               uint32_t typeBits)
/**********************************************************/
{
  VkPhysicalDeviceMemoryProperties props;
  vkGetPhysicalDeviceMemoryProperties(physicalDevice, &props);
  for (uint32_t i = 0; i < props.memoryTypeCount; ++i)
  {
    if ((typeBits & (1u << i)) && (props.memoryTypes[i].propertyFlags &
                                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
    {
      return i;
    }
  }
  return UINT32_MAX;
}

}  // namespace

namespace vkb
{

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

/**********************************************************/
OIDNDenoisePass::OIDNDenoisePass(VulkanContextManager* contextManager) :
    m_contextManager(contextManager)
/**********************************************************/
{
}

/**********************************************************/
std::unique_ptr<OIDNDenoisePass>
OIDNDenoisePass::create(VulkanContextManager* contextManager)
/**********************************************************/
{
  std::unique_ptr<OIDNDenoisePass> pass(new OIDNDenoisePass(contextManager));
  std::string error = pass->createOidnDevice();
  if (error.empty())
    error = pass->checkSharingSupport();
  if (error.empty())
    error = pass->createSharedSemaphore();
  if (!error.empty())
  {
    LOGW("Denoising is turned off: %s\n", error.c_str());
    pass->deinit();
    return nullptr;
  }
  return pass;
}

/**********************************************************/
void OIDNDenoisePass::deinit()
/**********************************************************/
{
  waitForSharedWork();
  destroyBuffers();
  m_oidnSemaphore.release();
  m_oidnDevice.release();

  if (m_semaphore != VK_NULL_HANDLE)
  {
    vkDestroySemaphore(m_contextManager->getDevice(), m_semaphore, nullptr);
    m_semaphore = VK_NULL_HANDLE;
  }
}

/**********************************************************/
void OIDNDenoisePass::setup(PassBuilder& builder)
/**********************************************************/
{
  builder.read(RenderOutput::Linear, PipelineStage::Transfer,
               ResourceState::TransferSrc);
  builder.read(RenderOutput::Albedo, PipelineStage::Transfer,
               ResourceState::TransferSrc);
  builder.read(RenderOutput::Normal, PipelineStage::Transfer,
               ResourceState::TransferSrc);
  builder.write(RenderOutput::Denoised, PipelineStage::Transfer,
                ResourceState::TransferDst);
}

// ---------------------------------------------------------------------------
// Execution
// ---------------------------------------------------------------------------

/**********************************************************/
void OIDNDenoisePass::execute(IRenderContext& ctx)
/**********************************************************/
{
  VulkanRenderContext& vkCtx = VulkanRenderContext::get(ctx);

  VkCommandBuffer cmd = vkCtx.cmdBuffer;
  const nvvk::GBuffer* gBuffers = vkCtx.gBuffers;
  const VkExtent2D size = gBuffers->getSize();

  // re-create buffers when the resolution changes.
  if (!m_failed && (size.width != m_size.width || size.height != m_size.height))
  {
    waitForSharedWork();
    destroyBuffers();
    if (const std::string error = createBuffers(size); !error.empty())
    {
      fail(error);
    }
  }

  if (m_failed)
  {
    copyLinearToDenoised(cmd, gBuffers, size);
    return;
  }

#ifdef PROFILE_APP
  core::ProfilerTimeline::FrameSectionID _profId{};
  const bool _profActive = (m_gpuTimer != nullptr);
  if (_profActive)
    _profId = m_gpuTimer->cmdFrameBeginSection(cmd, std::string(name()));
#endif

  if (m_schedule.isDue(vkCtx.denoiseFrame))
  {
    const uint64_t inputsReady = m_timelineValue + 1;
    const uint64_t outputReady = m_timelineValue + 2;

    copyInputs(cmd, gBuffers, size);
    submitInputs(vkCtx, inputsReady);

    // Queues the work on the GPU, and returns before it runs
    m_oidnDevice.waitSemaphoreAsync(m_oidnSemaphore, inputsReady);
    m_filter.executeAsync();
    m_oidnDevice.signalSemaphoreAsync(m_oidnSemaphore, outputReady);

    cmd = resumeFrame(vkCtx);
    if (const std::string error = takeOidnError(); error.empty())
    {
      m_timelineValue = outputReady;
      m_schedule.markDenoised(vkCtx.denoiseFrame);
      vkCtx.waitSemaphores.push_back(
          {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
           .semaphore = m_semaphore,
           .value = outputReady,
           .stageMask = VK_PIPELINE_STAGE_2_COPY_BIT});
      acquireOutput(cmd);
      copyOutputToDenoised(cmd, gBuffers, size);
    }
    else
    {
      // The output may never be signalled, so this frame must not wait for it
      fail(error);
      copyLinearToDenoised(cmd, gBuffers, size);
    }
  }
  else
  {
    // Show the last result again. It has to be copied, as the graph discards
    // the image contents every frame.
    copyOutputToDenoised(cmd, gBuffers, size);
  }

#ifdef PROFILE_APP
  if (_profActive)
    m_gpuTimer->cmdFrameEndSection(cmd, _profId);
#endif
}

/**********************************************************/
void OIDNDenoisePass::copyInputs(VkCommandBuffer cmd,
                                 const nvvk::GBuffer* gBuffers, VkExtent2D size)
/**********************************************************/
{
  const VkBufferImageCopy region{
      .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                           .layerCount = 1},
      .imageExtent = {size.width, size.height, 1}};
  const std::array<std::pair<RenderOutput, VkBuffer>, 3> inputs{
      {{RenderOutput::Linear, m_colorBuf.buffer},
       {RenderOutput::Albedo, m_albedoBuf.buffer},
       {RenderOutput::Normal, m_normalBuf.buffer}}};

  // Hand the buffers over to OIDN. They are never taken back, as the next copy
  // overwrites all of their contents.
  std::array<VkBufferMemoryBarrier2, 3> releases;
  for (size_t i = 0; i < inputs.size(); ++i)
  {
    const auto& [image, buffer] = inputs[i];
    vkCmdCopyImageToBuffer(cmd, gBuffers->getColorImage(image),
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1,
                           &region);
    releases[i] = {.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
                   .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
                   .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                   .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                   .dstAccessMask = VK_ACCESS_2_NONE,
                   .srcQueueFamilyIndex =
                       m_contextManager->getQueueInfo(0).familyIndex,
                   .dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
                   .buffer = buffer,
                   .size = VK_WHOLE_SIZE};
  }
  const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                    .bufferMemoryBarrierCount =
                                        static_cast<uint32_t>(releases.size()),
                                    .pBufferMemoryBarriers = releases.data()};
  vkCmdPipelineBarrier2(cmd, &dependency);
}

/**********************************************************/
void OIDNDenoisePass::submitInputs(VulkanRenderContext& ctx,
                                   uint64_t signalValue)
/**********************************************************/
{
  NVVK_CHECK(vkEndCommandBuffer(ctx.cmdBuffer));
  ctx.finishedCmdBuffers.push_back(ctx.cmdBuffer);

  std::vector<VkCommandBufferSubmitInfo> cmdInfos;
  cmdInfos.reserve(ctx.finishedCmdBuffers.size());
  for (VkCommandBuffer finished : ctx.finishedCmdBuffers)
  {
    cmdInfos.push_back({.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                        .commandBuffer = finished});
  }

  // OIDN must be done reading the last inputs before the copies replace them
  const VkSemaphoreSubmitInfo waitInfo{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = m_semaphore,
      .value = m_timelineValue,
      .stageMask = VK_PIPELINE_STAGE_2_COPY_BIT};
  // Also covers earlier frames that still copy from the output buffer
  const VkSemaphoreSubmitInfo signalInfo{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = m_semaphore,
      .value = signalValue,
      .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
  const VkSubmitInfo2 submitInfo{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                                 .waitSemaphoreInfoCount = 1,
                                 .pWaitSemaphoreInfos = &waitInfo,
                                 .commandBufferInfoCount =
                                     static_cast<uint32_t>(cmdInfos.size()),
                                 .pCommandBufferInfos = cmdInfos.data(),
                                 .signalSemaphoreInfoCount = 1,
                                 .pSignalSemaphoreInfos = &signalInfo};
  NVVK_CHECK(vkQueueSubmit2(m_contextManager->getQueueInfo(0).queue, 1,
                            &submitInfo, VK_NULL_HANDLE));

  // Already submitted, so endFrame must not submit them again
  ctx.finishedCmdBuffers.clear();
}

/**********************************************************/
VkCommandBuffer OIDNDenoisePass::resumeFrame(VulkanRenderContext& ctx)
/**********************************************************/
{
  const VkCommandBufferBeginInfo beginInfo{
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
  NVVK_CHECK(vkBeginCommandBuffer(ctx.resumeCmdBuffer, &beginInfo));

  // kEndPassIndex marks it as not owned by a pass. The next activatePass() ends
  // it and queues it for the final submit.
  ctx.cmdBuffer = ctx.resumeCmdBuffer;
  ctx.activeIndex = kEndPassIndex;
  return ctx.cmdBuffer;
}

/**********************************************************/
void OIDNDenoisePass::acquireOutput(VkCommandBuffer cmd)
/**********************************************************/
{
  const VkBufferMemoryBarrier2 acquire{
      .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,  // As the semaphore wait
      .srcAccessMask = VK_ACCESS_2_NONE,
      .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
      .dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
      .dstQueueFamilyIndex = m_contextManager->getQueueInfo(0).familyIndex,
      .buffer = m_outputBuf.buffer,
      .size = VK_WHOLE_SIZE};
  const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                    .bufferMemoryBarrierCount = 1,
                                    .pBufferMemoryBarriers = &acquire};
  vkCmdPipelineBarrier2(cmd, &dependency);
}

/**********************************************************/
void OIDNDenoisePass::copyOutputToDenoised(VkCommandBuffer cmd,
                                           const nvvk::GBuffer* gBuffers,
                                           VkExtent2D size)
/**********************************************************/
{
  const VkBufferImageCopy region{
      .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                           .layerCount = 1},
      .imageExtent = {size.width, size.height, 1}};
  vkCmdCopyBufferToImage(cmd, m_outputBuf.buffer,
                         gBuffers->getColorImage(RenderOutput::Denoised),
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

/**********************************************************/
void OIDNDenoisePass::copyLinearToDenoised(VkCommandBuffer cmd,
                                           const nvvk::GBuffer* gBuffers,
                                           VkExtent2D size)
/**********************************************************/
{
  const VkImageSubresourceLayers layers{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                        .layerCount = 1};
  const VkImageCopy region{.srcSubresource = layers,
                           .dstSubresource = layers,
                           .extent = {size.width, size.height, 1}};
  vkCmdCopyImage(cmd, gBuffers->getColorImage(RenderOutput::Linear),
                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 gBuffers->getColorImage(RenderOutput::Denoised),
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

/**********************************************************/
std::string OIDNDenoisePass::takeOidnError()
/**********************************************************/
{
  const char* message = nullptr;
  if (m_oidnDevice.getError(message) == oidn::Error{OIDN_ERROR_NONE})
  {
    return {};
  }
  return std::string("OIDN error: ") + (message ? message : "unknown");
}

/**********************************************************/
void OIDNDenoisePass::fail(const std::string& reason)
/**********************************************************/
{
  LOGW("Denoising is turned off: %s\n", reason.c_str());
  m_failed = true;
}

// ---------------------------------------------------------------------------
// Device and semaphore
// ---------------------------------------------------------------------------

/**********************************************************/
std::string OIDNDenoisePass::createOidnDevice()
/**********************************************************/
{
  VkPhysicalDeviceIDProperties ids{
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
  VkPhysicalDeviceProperties2 props{
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &ids};
  vkGetPhysicalDeviceProperties2(m_contextManager->getPhysicalDevice(), &props);

  // Memory can only be shared within one GPU
  oidn::UUID uuid{};
  static_assert(sizeof(uuid.bytes) == VK_UUID_SIZE);
  std::memcpy(uuid.bytes, ids.deviceUUID, VK_UUID_SIZE);
  m_oidnDevice = oidn::newDevice(uuid);

#ifdef _WIN32
  // Some drivers report different UUIDs to Vulkan and to the compute API
  if (!m_oidnDevice && ids.deviceLUIDValid)
  {
    oidn::LUID luid{};
    static_assert(sizeof(luid.bytes) == VK_LUID_SIZE);
    std::memcpy(luid.bytes, ids.deviceLUID, VK_LUID_SIZE);
    m_oidnDevice = oidn::newDevice(luid);
  }
#endif

  if (!m_oidnDevice)
  {
    const char* message = nullptr;
    oidn::getError(message);
    return std::string("OIDN does not support ") + props.properties.deviceName +
           " (" + (message ? message : "no matching device") + ")";
  }
  m_oidnDevice.commit();
  return takeOidnError();
}

/**********************************************************/
std::string OIDNDenoisePass::checkSharingSupport()
/**********************************************************/
{
  for (const char* extension : {kMemoryExtension, kSemaphoreExtension})
  {
    if (!m_contextManager->hasExtensionEnabled(extension))
    {
      return std::string("the Vulkan device does not support ") + extension;
    }
  }

  // What OIDN can import
  const int memoryTypes = m_oidnDevice.get<int>("externalMemoryTypes");
  if (!(memoryTypes & static_cast<int>(kOidnMemoryType)))
  {
    return "the OIDN device cannot import Vulkan memory";
  }
  const int semaphoreTypes = m_oidnDevice.get<int>("externalSemaphoreTypes");
  if (!(semaphoreTypes & static_cast<int>(kOidnSemaphoreType)))
  {
    return "the OIDN device cannot import Vulkan timeline semaphores";
  }

  // What Vulkan can export
  VkPhysicalDevice physicalDevice = m_contextManager->getPhysicalDevice();
  for (VkBufferUsageFlags usage : {kInputUsage, kOutputUsage})
  {
    const VkPhysicalDeviceExternalBufferInfo info{
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_BUFFER_INFO,
        .usage = usage,
        .handleType = kVkMemoryType};
    VkExternalBufferProperties props{
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_BUFFER_PROPERTIES};
    vkGetPhysicalDeviceExternalBufferProperties(physicalDevice, &info, &props);
    const VkExternalMemoryFeatureFlags features =
        props.externalMemoryProperties.externalMemoryFeatures;
    if (!(features & VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT))
    {
      return "the Vulkan device cannot export buffers";
    }
    if (features & VK_EXTERNAL_MEMORY_FEATURE_DEDICATED_ONLY_BIT)
    {
      m_dedicatedMemory = true;
    }
  }
  if (m_dedicatedMemory &&
      !(memoryTypes &
        static_cast<int>(oidn::ExternalMemoryTypeFlag::Dedicated)))
  {
    return "the OIDN device cannot import dedicated Vulkan memory";
  }

  const VkSemaphoreTypeCreateInfo typeInfo{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
      .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE};
  const VkPhysicalDeviceExternalSemaphoreInfo semaphoreInfo{
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO,
      .pNext = &typeInfo,
      .handleType = kVkSemaphoreType};
  VkExternalSemaphoreProperties semaphoreProps{
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
  vkGetPhysicalDeviceExternalSemaphoreProperties(physicalDevice, &semaphoreInfo,
                                                 &semaphoreProps);
  if (!(semaphoreProps.externalSemaphoreFeatures &
        VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT))
  {
    return "the Vulkan device cannot export timeline semaphores";
  }
  return {};
}

/**********************************************************/
std::string OIDNDenoisePass::createSharedSemaphore()
/**********************************************************/
{
  VkDevice device = m_contextManager->getDevice();

  const VkExportSemaphoreCreateInfo exportInfo{
      .sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,
      .handleTypes = kVkSemaphoreType};
  const VkSemaphoreTypeCreateInfo typeInfo{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
      .pNext = &exportInfo,
      .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
      .initialValue = m_timelineValue};
  const VkSemaphoreCreateInfo createInfo{
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &typeInfo};
  NVVK_CHECK(vkCreateSemaphore(device, &createInfo, nullptr, &m_semaphore));
  NVVK_DBG_NAME(m_semaphore);

  const ShareHandle handle = exportSemaphore(device, m_semaphore);
#ifdef _WIN32
  m_oidnSemaphore =
      m_oidnDevice.newSemaphore(kOidnSemaphoreType, handle, nullptr);
#else
  m_oidnSemaphore = m_oidnDevice.newSemaphore(kOidnSemaphoreType, handle);
#endif
  closeAfterImport(handle, m_oidnSemaphore);
  return takeOidnError();
}

// ---------------------------------------------------------------------------
// Buffers and filter
// ---------------------------------------------------------------------------

/**********************************************************/
void OIDNDenoisePass::waitForSharedWork()
/**********************************************************/
{
  m_contextManager->waitForDeviceIdle();
  if (m_oidnDevice)
  {
    m_oidnDevice.sync();
  }
}

/**********************************************************/
std::string OIDNDenoisePass::createBuffers(VkExtent2D size)
/**********************************************************/
{
  const size_t byteSize =
      static_cast<size_t>(size.width) * size.height * kBytesPerPixel;

  for (auto [buf, usage] : {std::pair{&m_colorBuf, kInputUsage},
                            std::pair{&m_albedoBuf, kInputUsage},
                            std::pair{&m_normalBuf, kInputUsage},
                            std::pair{&m_outputBuf, kOutputUsage}})
  {
    if (std::string error = createSharedBuffer(byteSize, usage, *buf);
        !error.empty())
    {
      return error;
    }
  }
  if (std::string error = rebuildFilter(size); !error.empty())
  {
    return error;
  }
  m_size = size;
  return {};
}

/**********************************************************/
std::string OIDNDenoisePass::createSharedBuffer(size_t byteSize,
                                                VkBufferUsageFlags usage,
                                                SharedBuffer& buf)
/**********************************************************/
{
  VkDevice device = m_contextManager->getDevice();

  const VkExternalMemoryBufferCreateInfo externalInfo{
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
      .handleTypes = kVkMemoryType};
  const VkBufferCreateInfo bufferInfo{.sType =
                                          VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                      .pNext = &externalInfo,
                                      .size = byteSize,
                                      .usage = usage,
                                      .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
  NVVK_CHECK(vkCreateBuffer(device, &bufferInfo, nullptr, &buf.buffer));
  NVVK_DBG_NAME(buf.buffer);

  VkMemoryRequirements requirements;
  vkGetBufferMemoryRequirements(device, buf.buffer, &requirements);
  const uint32_t memoryType = findDeviceLocalMemory(
      m_contextManager->getPhysicalDevice(), requirements.memoryTypeBits);
  if (memoryType == UINT32_MAX)
  {
    return "there is no GPU memory that can be shared";
  }

  const VkMemoryDedicatedAllocateInfo dedicatedInfo{
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .buffer = buf.buffer};
  const VkExportMemoryAllocateInfo exportInfo{
      .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
      .pNext = m_dedicatedMemory ? &dedicatedInfo : nullptr,
      .handleTypes = kVkMemoryType};
  const VkMemoryAllocateInfo allocInfo{
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &exportInfo,
      .allocationSize = requirements.size,
      .memoryTypeIndex = memoryType};
  if (vkAllocateMemory(device, &allocInfo, nullptr, &buf.memory) != VK_SUCCESS)
  {
    return "there is not enough GPU memory";
  }
  NVVK_CHECK(vkBindBufferMemory(device, buf.buffer, buf.memory, 0));

  oidn::ExternalMemoryTypeFlags memoryFlags = kOidnMemoryType;
  if (m_dedicatedMemory)
  {
    memoryFlags = memoryFlags | oidn::ExternalMemoryTypeFlag::Dedicated;
  }
  const ShareHandle handle = exportMemory(device, buf.memory);
#ifdef _WIN32
  buf.oidnBuf =
      m_oidnDevice.newBuffer(memoryFlags, handle, nullptr, requirements.size);
#else
  buf.oidnBuf = m_oidnDevice.newBuffer(memoryFlags, handle, requirements.size);
#endif
  closeAfterImport(handle, buf.oidnBuf);
  return takeOidnError();
}

/**********************************************************/
std::string OIDNDenoisePass::rebuildFilter(VkExtent2D size)
/**********************************************************/
{
  m_filter = m_oidnDevice.newFilter("RT");

  const size_t rowStride = size.width * kBytesPerPixel;
  const auto setImage = [&](const char* name, const SharedBuffer& buf)
  {
    m_filter.setImage(name, buf.oidnBuf, oidn::Format::Float3, size.width,
                      size.height, 0, kBytesPerPixel, rowStride);
  };
  setImage("color", m_colorBuf);
  setImage("albedo", m_albedoBuf);
  setImage("normal", m_normalBuf);
  setImage("output", m_outputBuf);

  m_filter.set("quality", OIDN_QUALITY_FAST);
  m_filter.set("hdr", true);
  m_filter.commit();
  return takeOidnError();
}

/**********************************************************/
void OIDNDenoisePass::destroyBuffers()
/**********************************************************/
{
  m_filter.release();  // Must be released before the buffers it references

  destroyBuffer(m_colorBuf);
  destroyBuffer(m_albedoBuf);
  destroyBuffer(m_normalBuf);
  destroyBuffer(m_outputBuf);
  m_schedule.invalidate();
  m_size = {};
}

/**********************************************************/
void OIDNDenoisePass::destroyBuffer(SharedBuffer& buf)
/**********************************************************/
{
  buf.oidnBuf.release();  // Release OIDN side first

  VkDevice device = m_contextManager->getDevice();
  vkDestroyBuffer(device, buf.buffer, nullptr);
  vkFreeMemory(device, buf.memory, nullptr);
  buf.buffer = VK_NULL_HANDLE;
  buf.memory = VK_NULL_HANDLE;
}

}  // namespace vkb
