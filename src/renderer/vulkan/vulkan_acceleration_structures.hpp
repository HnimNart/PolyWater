#pragma once

#include <volk/volk.h>

#include <optional>
#include <vector>

#include <nvvk/acceleration_structures.hpp>

// Forward Declarations
namespace scene
{
class SceneResourcesManager;
}  // namespace scene
class ShaderManager;
namespace shaderio
{
struct MeshPrimitive;
}

namespace vkb
{

class VulkanContextManager;

class VulkanAccelerationStructures
{
public:
  static std::unique_ptr<VulkanAccelerationStructures>
  create(VulkanContextManager* core);
  void clear();

  ~VulkanAccelerationStructures();
  void build(const scene::SceneResourcesManager& scene,
             const ShaderManager& materialManager);

  // Takes over the current instances. recordUpdate() sends them to the GPU.
  void updateInstances(const scene::SceneResourcesManager& scene,
                       const ShaderManager& materialManager);
  [[nodiscard]] bool updatePending() const noexcept
  {
    return m_pendingInstances.has_value();
  }
  void recordUpdate(VkCommandBuffer cmd,
                    const nvvk::SemaphoreState& uploadState);
  void releaseFinished();
  nvvk::AccelerationStructure tlas() const;

  /**
   * @brief Keeps the merged shadow geometry current. Call once per frame when
   * a pass traces shadowTlas(). Waits for the device when it has to rebuild.
   */
  void updateShadowGeometry(const scene::SceneResourcesManager& scene);

  /**
   * @brief Structure for visibility rays, which only ask if something was hit.
   * @return The merged scene, or tlas() while the merged scene is out of date.
   */
  nvvk::AccelerationStructure shadowTlas() const;

private:
  void init(VulkanContextManager* backend);
  void deinit();

  void buildBLAS(const scene::SceneResourcesManager& scene);
  std::vector<VkAccelerationStructureInstanceKHR>
  buildTLAS(const scene::SceneResourcesManager& scene,
            const ShaderManager& materialManager);

  nvvk::AccelerationStructureGeometryInfo
  primitiveToGeometry(const shaderio::MeshPrimitive& mesh);
  void buildShadowGeometry(const scene::SceneResourcesManager& scene);

  VulkanContextManager* m_context = nullptr;
  nvvk::AccelerationStructureHelper m_asBuilder{};
  // Empty lists count too, they remove the last instance
  std::optional<std::vector<VkAccelerationStructureInstanceKHR>>
      m_pendingInstances;

  // Frames in flight may still trace these
  struct RetiredTlas
  {
    nvvk::AccelerationStructure tlas;
    nvvk::Buffer instances;
    nvvk::Buffer scratch;
    nvvk::SemaphoreState state;
  };
  void retireTlas(const nvvk::SemaphoreState& state);
  void destroyRetired(RetiredTlas& retired);

  std::vector<RetiredTlas> m_retiredTlas;

  nvvk::AccelerationStructureHelper m_shadowBuilder{};
  nvvk::StagingUploader m_shadowUploader{};
  bool m_shadowOutdated = false;
  uint32_t m_framesUntilShadowBuild = 0;
};
}  // namespace vkb
