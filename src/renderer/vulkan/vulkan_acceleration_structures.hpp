#pragma once

#include <volk/volk.h>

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
    return !m_pendingInstances.empty();
  }
  void recordUpdate(VkCommandBuffer cmd,
                    const nvvk::SemaphoreState& uploadState);
  void releaseFinished();
  nvvk::AccelerationStructure tlas() const;

private:
  void init(VulkanContextManager* backend);
  void deinit();

  void buildBLAS(const scene::SceneResourcesManager& scene);
  std::vector<VkAccelerationStructureInstanceKHR>
  buildTLAS(const scene::SceneResourcesManager& scene,
            const ShaderManager& materialManager);

  nvvk::AccelerationStructureGeometryInfo
  primitiveToGeometry(const shaderio::MeshPrimitive& mesh);
  nvvk::AccelerationStructureHelper m_asBuilder{};
  std::vector<VkAccelerationStructureInstanceKHR> m_pendingInstances;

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

  VulkanContextManager* m_context{};
  std::vector<RetiredTlas> m_retiredTlas;
};
}  // namespace vkb
