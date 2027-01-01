#pragma once

#include <map>
#include <optional>
#include <span>
#include <vector>

#include <nvvk/descriptors.hpp>
#include <nvvk/sampler_pool.hpp>
#include <nvvk/semaphore.hpp>

// Project Includes
#include "backend/interfaces/device_assets_interface.hpp"
#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "core/image.hpp"
#include "shaders/shared/bindings.h"

// Forward Declarations
namespace tinygltf
{
class Model;
}
namespace nvvk
{
class DescriptorPack;
class StagingUploader;
}  // namespace nvvk
namespace core
{
struct PrimitiveMesh;
}

namespace vkb
{

// Holds the GPU-side buffers for the scene geometry and assets
struct VulkanSceneGpuData
{
  // Shader Storage Buffers (SSBOs)
  nvvk::Buffer bMeshes;       // Mesh metadata array
  nvvk::Buffer bInstances;    // Instance metadata array
  nvvk::Buffer bMaterials;    // Material data array
  nvvk::Buffer bMeshletRefs;  // Meshlets of all instances, for the task shader
  uint32_t meshletRefCount = 0;
  // VisibleMeshlets and then its list. Written by the meshlet lighting pass.
  nvvk::Buffer bVisibleMeshlets;

  // Uniform Buffers (UBOs)
  nvvk::Buffer bSceneInfo;       // Global SceneInfo struct
  nvvk::Buffer bSceneResources;  // Pointers to other buffers (BDA)

  std::vector<nvvk::Buffer>
      bDatas;  // Binary data per scene (Vertex/Index buffers)
  // Mapping: meshToBufferIndex[meshIndex] -> bufferIndex in bGltfDatas
  std::unordered_map<IDeviceAssets::MeshID, uint32_t> meshToBufferIndex;
};

// Concrete implementation of resource uploading/management for Vulkan.
class VulkanSceneAssetManager final : public IDeviceAssets
{
public:
  // -------------------------------------------------------------------------
  // Lifecycle & Upload Flow
  //    Init/Deinit and command buffer management for staging uploads.
  // -------------------------------------------------------------------------
  // frameTimeline is signaled with the frame number when a frame is finished
  VulkanSceneAssetManager(VulkanContextManager* backend,
                          VkSemaphore frameTimeline);
  void deinit() override;
  void clear();

  void beginUploading() override;
  void endUploading() override;

  // -------------------------------------------------------------------------
  // Uploads Within a Frame
  //    Changes made outside of beginUploading()/endUploading() are recorded
  //    into the next frame, so that nothing waits for the GPU.
  // -------------------------------------------------------------------------
  [[nodiscard]] bool uploadsPending() const noexcept
  {
    return m_uploadsPending;
  }
  void recordUploads(VkCommandBuffer cmd);
  // Call after everything that uses uploadState() is recorded. The memory is
  // released once the timeline has reached the value.
  void finishUploads(uint64_t timelineValue);
  void releaseFinishedUploads();
  const nvvk::SemaphoreState& uploadState() const { return m_uploadState; }

  // Every frame number is higher, so this value is always signaled
  static constexpr uint64_t kSignaledValue = 1;

  // -------------------------------------------------------------------------
  // Geometry & Model Management (Initialization)
  //    Uploading static model data (GLTF buffers) and initial mesh setup.
  // -------------------------------------------------------------------------
  IDeviceAssets::BufferHandle
  upload(const std::span<const uint8_t>& data) override;
  void destroyBuffer(BufferID id) override;

  void linkMeshToBuffer(MeshID id, BufferID bufferIndex) override;
  void uploadSceneResoures(
      const std::vector<shaderio::MeshPrimitive>& meshes,
      const std::vector<shaderio::Instance>& instances,
      const std::vector<shaderio::Material>& materials) override;

  const VulkanSceneGpuData& deviceResources() const { return m_data; }
  const nvvk::Buffer& getBufferFromIndex(MeshID meshIndex) const;

  // -------------------------------------------------------------------------
  // Scene Data Updates (Per-Frame / Dynamic)
  //    Updating SSBOs and UBOs when scene state changes (animation, editing).
  // -------------------------------------------------------------------------
  void update(const std::vector<shaderio::MeshPrimitive>&) override;
  void queueInstances(const std::vector<shaderio::Instance>&) override;
  void queueMaterials(const std::vector<shaderio::Material>&) override;

  VkDeviceAddress update(VkCommandBuffer cmd,
                         const shaderio::SceneInfo& sceneInfo) const;
  VkDeviceAddress getSceneResources() const;

  // -------------------------------------------------------------------------
  // Texture & Bindless Descriptor Management
  //    Handling image creation, GPU upload, and descriptor set manipulation.
  // -------------------------------------------------------------------------
  bool destroyTexture(TextureID id) override;
  bool addAndUploadTexture(const core::Image& image, TextureID& id,
                           bool immediate = false) override;
  TextureID reserveTextureSlot() override;
  uint64_t getTextureHandle(TextureID id) override;

  // Bindless Array Updates

  // Accessors
  uint32_t getMaximumNumberOfTextures() const { return MAX_SCENE_TEXTURES; }
  const std::map<TextureID, nvvk::Image>& textures() const
  {
    return m_textures;
  }
  nvvk::SamplerPool& samplerPool() { return m_samplerPool; }
  const nvvk::DescriptorPack& getDesriptorPack() const { return m_descPack; }

private:
  // -------------------------------------------------------------------------
  // Internal Texture & Descriptor Helpers
  // -------------------------------------------------------------------------
  void createDesctriptorLayout();
  void pushTextureUpdates(const std::map<TextureID, nvvk::Image>& updates);
  nvvk::Image createImageFromRaw(const core::Image& raw,
                                 nvvk::StagingUploader& staging,
                                 bool sRgb = true);

  // -------------------------------------------------------------------------
  // Internal Buffer Lifecycle Helpers
  // -------------------------------------------------------------------------
  bool registerTexture(const core::Image& image, TextureID& id);
  void destroyTextureImage(nvvk::Image& image);
  [[nodiscard]] bool canGenerateMipmaps(VkFormat format) const;
  void generateMipmaps(VkCommandBuffer cmd);
  void createSceneBuffers(const std::vector<shaderio::MeshPrimitive>& meshes,
                          const std::vector<shaderio::Instance>& instances,
                          const std::vector<shaderio::Material>& materials);
  void clearSceneBuffers();
  void discardUploads();
  void setMeshletCounts(const std::vector<shaderio::MeshPrimitive>& meshes);
  void setInstanceMeshes(const std::vector<shaderio::Instance>& instances);
  void updateMeshletRefs();
  void createVisibleMeshlets();
  void uploadTextures();  // Legacy/Batch update
  void updateTextureDescriptorSets(const std::vector<TextureID>& indices);

  void allocBuffer(nvvk::Buffer& buffer, size_t bytes,
                   VkBufferUsageFlags2KHR usage);
  void destroyBuffer(nvvk::Buffer& buffer);

  template <typename T>
  void createBuffer(nvvk::Buffer& buffer, const std::span<T>& dataSpan,
                    VkBufferUsageFlags2KHR usage);

  template <typename T>
  void updateBuffer(nvvk::Buffer& buffer, std::span<T>&& dataSpan);

  // -------------------------------------------------------------------------
  // Constants
  // -------------------------------------------------------------------------
  static constexpr float kMaxAnisotropy = 16.0f;

  static constexpr VkBufferUsageFlags2KHR storageUsage =
      VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT |
      VK_BUFFER_USAGE_2_TRANSFER_DST_BIT | VK_BUFFER_USAGE_2_TRANSFER_SRC_BIT;

  static constexpr VkBufferUsageFlags2KHR uniformUsage =
      VK_BUFFER_USAGE_2_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_2_TRANSFER_DST_BIT;

  static constexpr VkBufferUsageFlags2KHR meshBufferUsage =
      VK_BUFFER_USAGE_2_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_2_INDEX_BUFFER_BIT |
      VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT |
      VK_BUFFER_USAGE_2_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;

  // -------------------------------------------------------------------------
  // Members
  // -------------------------------------------------------------------------
  VulkanContextManager* m_context_manager = nullptr;
  VulkanSceneGpuData m_data{};

  // Textures & Descriptors
  VkDescriptorSetLayout m_descriptorSetLayout = VK_NULL_HANDLE;
  nvvk::DescriptorPack m_descPack{};
  std::map<TextureID, nvvk::Image> m_textures{};
  nvvk::SamplerPool m_samplerPool{};
  float m_maxAnisotropy = 1.0f;             // 1 if the device has none
  std::vector<TextureID> m_pendingMipmaps;  // Generated with the next upload

  // Upload State
  VkCommandBuffer m_cmd = VK_NULL_HANDLE;
  VkSemaphore m_frameTimeline = VK_NULL_HANDLE;
  nvvk::SemaphoreState m_uploadState;  // Shared by all pending uploads
  bool m_uploadsPending = false;
  std::optional<std::vector<shaderio::Instance>> m_pendingInstances;
  std::optional<std::vector<shaderio::Material>> m_pendingMaterials;

  // The meshlet list only depends on these, so moving an instance keeps it
  std::vector<uint32_t> m_meshletCounts;        // Per mesh
  std::vector<uint32_t> m_instanceMeshes;       // Mesh index per instance
  std::vector<uint32_t> m_listedMeshletCounts;  // Per instance, as uploaded

  // Frames in flight may still read these
  struct RetiredBuffer
  {
    nvvk::Buffer buffer;
    nvvk::SemaphoreState state;
  };
  std::vector<RetiredBuffer> m_retiredBuffers;

  uint32_t m_meshIdCounter = 0;
  std::vector<BufferID> m_freeBufferIndices;
  std::vector<TextureID> m_freeTextureIndices;
  uint m_nextTextureId{1};  // 0 is reserved for system
};
}  // namespace vkb
