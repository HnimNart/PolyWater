#pragma once

#include <volk/volk.h>

#include <nvvk/check_error.hpp>
#include <nvvk/commands.hpp>
#include <nvvk/context.hpp>
#include <nvvk/resource_allocator.hpp>
#include <nvvk/staging.hpp>
#include <nvvk/swapchain.hpp>
#include <nvvk/validation_settings.hpp>

#include "backend/interfaces/app_info.hpp"
#include "shaders/shared/structs.h"

namespace vkb
{

// Shader workgroup sizes that suit the GPU, for specialization constants
struct WorkgroupSizes
{
  uint32_t compute = 16;  // Width and height
  uint32_t task = 32;
  uint32_t mesh = 64;
};

class VulkanContextManager
{
public:
  bool init(const app::ApplicationCreateInfo& appInfo);
  void deinit();

  // Accessors
  VkDevice getDevice() const { return m_vkContext.getDevice(); }
  VkPhysicalDevice getPhysicalDevice() const
  {
    return m_vkContext.getPhysicalDevice();
  }
  VkInstance getInstance() const { return m_vkContext.getInstance(); }
  const nvvk::QueueInfo& getQueueInfo(uint32_t index) const
  {
    return m_vkContext.getQueueInfo(index);
  }
  bool hasExtensionEnabled(const char* name) const
  {
    return m_vkContext.hasExtensionEnabled(name);
  }
  const WorkgroupSizes& getWorkgroupSizes() const { return m_workgroupSizes; }
  VkDescriptorPool getDescriptorPool() const { return m_descriptorPool; }
  VkCommandPool getTransientCmdPool() const { return m_transientCmdPool; }

  nvvk::ResourceAllocator& getAllocator() { return m_allocator; }
  nvvk::StagingUploader& getStagingUploader() { return m_stagingUploader; }

  // Utility methods
  VkCommandBuffer startSingleTimeCmd();
  void endSingleTimeCmd(VkCommandBuffer cmd);
  void waitForDeviceIdle();

private:
  void setupAllocator();
  nvvk::Context m_vkContext;
  WorkgroupSizes m_workgroupSizes;
  VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
  VkCommandPool m_transientCmdPool = VK_NULL_HANDLE;

  nvvk::ResourceAllocator m_allocator;
  nvvk::StagingUploader m_stagingUploader;

  static constexpr uint32_t m_maxTexturePool = MAX_SCENE_TEXTURES;

  void setupWorkgroupSizes();
  void setupDescriptorPool();
  void setupTransientCommandPool();
};
}  // namespace vkb
