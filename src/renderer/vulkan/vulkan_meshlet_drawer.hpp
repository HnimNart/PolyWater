#pragma once

#include <volk/volk.h>

#include <array>

#include <nvvk/descriptors.hpp>
#include <nvvk/resources.hpp>

// Forward declarations
namespace vkb
{
class VulkanAccelerationStructures;
class VulkanContextManager;
class VulkanRenderContext;
class VulkanSceneAssetManager;

// Culls and draws the meshlets of the scene. The meshlet passes share one, so
// that they draw the same meshlets with the same task and mesh shaders.
class VulkanMeshletDrawer
{
public:
  VulkanMeshletDrawer(VulkanContextManager* context,
                      const VulkanSceneAssetManager* assets,
                      const nvvk::Image* hiZTexture,
                      const VulkanAccelerationStructures* accel);
  ~VulkanMeshletDrawer();
  VulkanMeshletDrawer(const VulkanMeshletDrawer&) = delete;
  VulkanMeshletDrawer& operator=(const VulkanMeshletDrawer&) = delete;

  /**
   * @brief Draws the depth of the meshlets that drawAll() drew last time, from
   * the current camera. Call while rendering.
   */
  void drawPreviouslyVisible(const VulkanRenderContext& ctx) const;

  /**
   * @brief Draws the meshlets that pass the test against the current Hi-Z, and
   * lists them for drawPreviouslyVisible(). Call while rendering, between
   * beginVisibleList() and endVisibleList(). Cutout meshlets are drawn with
   * their own shader and not listed.
   */
  void drawAll(const VulkanRenderContext& ctx, VkShaderEXT fragmentShader,
               VkShaderEXT cutoutShader) const;

  /**
   * @brief Empties the list of visible meshlets. Call outside of rendering.
   */
  void beginVisibleList(VkCommandBuffer cmd) const;

  /**
   * @brief Makes the list readable. Call outside of rendering.
   */
  void endVisibleList(VkCommandBuffer cmd) const;

  /**
   * @brief Creates a fragment shader that works with drawAll(). The caller
   * destroys it. Only task and mesh shaders have a workgroup size.
   */
  [[nodiscard]] VkShaderEXT createShader(const VkShaderModuleCreateInfo& code,
                                         VkShaderStageFlagBits stage,
                                         VkShaderStageFlags nextStage,
                                         const char* entryPoint,
                                         uint32_t workgroupSize = 0) const;

private:
  [[nodiscard]] std::array<VkDescriptorSetLayout, 2>
  descriptorSetLayouts() const;
  void createPipelineLayout();
  void createShaders();
  void bindState(const VulkanRenderContext& ctx, VkShaderEXT taskShader,
                 VkShaderEXT fragmentShader) const;

  VulkanContextManager* m_context = nullptr;
  const VulkanSceneAssetManager* m_assets = nullptr;
  const nvvk::Image* m_hiZTexture = nullptr;
  const VulkanAccelerationStructures* m_accel = nullptr;

  nvvk::DescriptorPack m_passDescPack;
  VkPipelineLayout m_pipelineLayout{};
  VkShaderEXT m_taskShader{};         // Culls all opaque meshlets
  VkShaderEXT m_cutoutTaskShader{};   // Culls all cutout meshlets
  VkShaderEXT m_visibleTaskShader{};  // Reads the visible list
  VkShaderEXT m_meshShader{};
};
}  // namespace vkb
