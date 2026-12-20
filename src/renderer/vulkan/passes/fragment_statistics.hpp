#pragma once

#include <volk/volk.h>

#ifdef PROFILE_APP
#include <unordered_map>

#include "backend/vulkan/core/vulkan_render_context.hpp"
#include "core/logger.hpp"
#endif

namespace vkb
{

#ifdef PROFILE_APP
// Each frame owns a command pool. Its previous submission has completed
// when that pool is reused, so its query can be read without waiting on the
// GPU.
class FragmentStatistics
{
public:
  /**********************************************************/
  bool begin(const VulkanRenderContext& ctx, VkPhysicalDevice physicalDevice,
             VkExtent2D extent, const std::string_view& passName)
  /**********************************************************/
  {
    if (m_unavailable || extent.width == 0 || extent.height == 0)
      return false;

    if (!m_checked)
    {
      VkPhysicalDeviceFeatures features{};
      vkGetPhysicalDeviceFeatures(physicalDevice, &features);
      m_checked = true;
      if (!features.pipelineStatisticsQuery)
      {
        LOGW("Fragment statistics unavailable: pipelineStatisticsQuery not "
             "supported\n");
        m_unavailable = true;
        return false;
      }
    }

    auto& slot = m_slots[ctx.cmdPool];
    if (slot.pool == VK_NULL_HANDLE)
    {
      const VkQueryPoolCreateInfo info{
          .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
          .queryType = VK_QUERY_TYPE_PIPELINE_STATISTICS,
          .queryCount = 1,
          .pipelineStatistics =
              VK_QUERY_PIPELINE_STATISTIC_FRAGMENT_SHADER_INVOCATIONS_BIT};
      if (vkCreateQueryPool(ctx.device, &info, nullptr, &slot.pool) !=
          VK_SUCCESS)
      {
        LOGW("Could not create fragment statistics query pool\n");
        m_unavailable = true;
        return false;
      }
    }

    if (slot.pending)
    {
      uint64_t invocations = 0;
      VkResult result = vkGetQueryPoolResults(
          ctx.device, slot.pool, 0, 1, sizeof(invocations), &invocations,
          sizeof(invocations), VK_QUERY_RESULT_64_BIT);
      if (result == VK_SUCCESS)
      {
        ++m_results;
        if (m_results == 1 || m_results % 1024 == 0)
        {
          double ratio = double(invocations) / double(slot.viewportPixels);
          LOGI("%s fragment invocations: %llu, invocations/viewport pixel: "
               "%.3fx\n",
               passName.data(), static_cast<unsigned long long>(invocations),
               ratio);
        }
      }
      else
        LOGW("%s fragment statistics read failed (%d)\n", passName,
             int(result));
      slot.pending = false;
    }

    slot.viewportPixels = uint64_t(extent.width) * extent.height;
    vkCmdResetQueryPool(ctx.cmdBuffer, slot.pool, 0, 1);
    vkCmdBeginQuery(ctx.cmdBuffer, slot.pool, 0, 0);
    return true;
  }

  /**********************************************************/
  void end(const VulkanRenderContext& ctx)
  /**********************************************************/
  {
    auto& slot = m_slots.at(ctx.cmdPool);
    vkCmdEndQuery(ctx.cmdBuffer, slot.pool, 0);
    slot.pending = true;
  }

  /**********************************************************/
  void deinit(VkDevice device)
  /**********************************************************/
  {
    for (const auto& entry : m_slots)
      if (entry.second.pool != VK_NULL_HANDLE)
        vkDestroyQueryPool(device, entry.second.pool, nullptr);
    m_slots.clear();
    m_checked = false;
    m_unavailable = false;
    m_results = 0;
  }

private:
  struct Slot
  {
    VkQueryPool pool = VK_NULL_HANDLE;
    uint64_t viewportPixels = 0;
    bool pending = false;
  };
  std::unordered_map<VkCommandPool, Slot> m_slots;
  bool m_checked = false;
  bool m_unavailable = false;
  uint64_t m_results = 0;
};

#else
class VulkanRenderContext;

// Keep raster pass call sites unchanged when profiling is disabled.
class FragmentStatistics
{
public:
  bool begin(const VulkanRenderContext&, VkPhysicalDevice, VkExtent2D,
             const char*)
  {
    return false;
  }
  void end(const VulkanRenderContext&) {}
  void deinit(VkDevice) {}
};
#endif

}  // namespace vkb
