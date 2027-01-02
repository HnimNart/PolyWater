#include "vulkan_scene_asset_manager.hpp"

#include <backends/imgui_impl_vulkan.h>
#include <tinygltf/tiny_gltf.h>
#include <volk/volk.h>

#include <algorithm>
#include <array>

#include <core/file_operations.hpp>
#include <core/shape/primitives.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <nvvk/barriers.hpp>
#include <nvvk/check_error.hpp>
#include <nvvk/commands.hpp>
#include <nvvk/debug_util.hpp>
#include <nvvk/default_structs.hpp>
#include <nvvk/descriptors.hpp>
#include <nvvk/formats.hpp>
#include <nvvk/mipmaps.hpp>

#include "core/timers.hpp"
#include "image.hpp"
#include "shaders/shared/structs.h"

namespace vkb
{

// -------------------------------------------------------------------------
// Lifecycle & Initialization
// -------------------------------------------------------------------------

/**********************************************************/
VulkanSceneAssetManager::VulkanSceneAssetManager(
    VulkanContextManager* contextManager, VkSemaphore frameTimeline) :
    m_frameTimeline(frameTimeline),
    m_uploadState(nvvk::SemaphoreState::makeDynamic(frameTimeline))
/**********************************************************/
{
  m_context_manager = contextManager;
  m_samplerPool.init(m_context_manager->getDevice());
  const VkPhysicalDevice physicalDevice =
      m_context_manager->getPhysicalDevice();
  VkPhysicalDeviceFeatures features{};
  vkGetPhysicalDeviceFeatures(physicalDevice, &features);
  if (features.samplerAnisotropy)
  {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice, &properties);
    m_maxAnisotropy =
        std::min(kMaxAnisotropy, properties.limits.maxSamplerAnisotropy);
  }
  createDesctriptorLayout();
}

/**********************************************************/
void VulkanSceneAssetManager::deinit()
/**********************************************************/
{
  clear();
  m_samplerPool.deinit();
  m_descPack.deinit();
}

/**********************************************************/
void VulkanSceneAssetManager::clear()
/**********************************************************/
{
  clearSceneBuffers();
  for (auto& [id, texture] : m_textures)
    destroyTextureImage(texture);
  for (auto& data : m_data.bDatas)
  {
    destroyBuffer(data);
  }
  discardUploads();
  m_textures.clear();
  m_data = {};
  m_meshletCounts.clear();
  m_instanceMeshes.clear();

  m_freeBufferIndices.clear();
  m_freeTextureIndices.clear();
  m_nextTextureId = 1;
}

// -------------------------------------------------------------------------
// Upload Flow Control
// -------------------------------------------------------------------------

/**********************************************************/
void VulkanSceneAssetManager::beginUploading()
/**********************************************************/
{
  if (m_cmd != VK_NULL_HANDLE)
  {
    throw std::runtime_error(
        "BeginUploading() called while another upload is in progress.");
  }
  m_cmd = m_context_manager->startSingleTimeCmd();
}

/**********************************************************/
void VulkanSceneAssetManager::endUploading()
/**********************************************************/
{
  assert(m_cmd != VK_NULL_HANDLE);
  recordUploads(m_cmd);
  m_context_manager->endSingleTimeCmd(m_cmd);
  finishUploads(kSignaledValue);
  m_cmd = VK_NULL_HANDLE;
}

/**********************************************************/
void VulkanSceneAssetManager::recordUploads(VkCommandBuffer cmd)
/**********************************************************/
{
  if (m_pendingInstances)
  {
    updateBuffer(m_data.bInstances, std::span(*m_pendingInstances));
    setInstanceMeshes(*m_pendingInstances);
    m_pendingInstances.reset();
  }
  if (m_pendingMaterials)
  {
    updateBuffer(m_data.bMaterials, std::span(*m_pendingMaterials));
    m_pendingMaterials.reset();
  }
  updateMeshletRefs();

  // The frames share these buffers, so the earlier ones have to finish reading
  nvvk::cmdMemoryBarrier(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                         VK_ACCESS_2_MEMORY_WRITE_BIT,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT);
  m_context_manager->getStagingUploader().cmdUploadAppended(cmd);
  generateMipmaps(cmd);
  nvvk::cmdMemoryBarrier(cmd, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT,
                         VK_ACCESS_2_MEMORY_READ_BIT);
}

/**********************************************************/
void VulkanSceneAssetManager::finishUploads(uint64_t timelineValue)
/**********************************************************/
{
  // Reaches all copies of the state in the staging and the retired buffers
  m_uploadState.setDynamicValue(timelineValue);
  m_uploadState = nvvk::SemaphoreState::makeDynamic(m_frameTimeline);
  m_uploadsPending = false;
}

/**********************************************************/
void VulkanSceneAssetManager::releaseFinishedUploads()
/**********************************************************/
{
  m_context_manager->getStagingUploader().releaseStaging();
  std::erase_if(
      m_retiredBuffers,
      [this](RetiredBuffer& retired)
      {
        if (!retired.state.testSignaled(m_context_manager->getDevice()))
        {
          return false;
        }
        m_context_manager->getAllocator().destroyBuffer(retired.buffer);
        return true;
      });
}

/**********************************************************/
void VulkanSceneAssetManager::discardUploads()
/**********************************************************/
{
  // Only valid while the device is idle
  m_pendingInstances.reset();
  m_pendingMaterials.reset();
  m_pendingMipmaps.clear();
  m_context_manager->getStagingUploader().cancelAppended();
  m_context_manager->getStagingUploader().releaseStaging(true);
  for (RetiredBuffer& retired : m_retiredBuffers)
  {
    m_context_manager->getAllocator().destroyBuffer(retired.buffer);
  }
  m_retiredBuffers.clear();
  m_uploadsPending = false;
}

// -------------------------------------------------------------------------
// Texture & Bindless Management
// -------------------------------------------------------------------------

/**********************************************************/
IDeviceAssets::TextureID VulkanSceneAssetManager::reserveTextureSlot()
/**********************************************************/
{
  TextureID textureId;
  // Check the free list first
  if (!m_freeTextureIndices.empty())
  {
    textureId = m_freeTextureIndices.back();
    m_freeTextureIndices.pop_back();
  }
  else
  {
    if (m_nextTextureId >= MAX_SCENE_TEXTURES)
      throw std::runtime_error("Scene texture capacity exhausted");
    textureId = m_nextTextureId++;
  }
  // Ensure the slot exists in the map so addTexture can find it
  m_textures[textureId] = nvvk::Image{};
  assert(textureId < MAX_SCENE_TEXTURES);
  return textureId;
}

/**********************************************************/
void VulkanSceneAssetManager::destroyTextureImage(nvvk::Image& image)
/**********************************************************/
{
  if (image.cachedDesriptor != VK_NULL_HANDLE)
    ImGui_ImplVulkan_RemoveTexture(image.cachedDesriptor);
  if (image.descriptor.sampler != VK_NULL_HANDLE)
    m_samplerPool.releaseSampler(image.descriptor.sampler);
  if (image.image != VK_NULL_HANDLE)
    m_context_manager->getAllocator().destroyImage(image);
  image = {};
}

/**********************************************************/
bool VulkanSceneAssetManager::destroyTexture(TextureID id)
/**********************************************************/
{
  auto it = m_textures.find(id);
  if (it == m_textures.end())
  {
    return false;
  }
  m_context_manager->waitForDeviceIdle();
  destroyTextureImage(it->second);
  m_textures.erase(it);
  m_freeTextureIndices.push_back(id);
  return true;
}

/**********************************************************/
bool VulkanSceneAssetManager::registerTexture(const core::Image& image,
                                              TextureID& textureId)
/**********************************************************/
{
  if (textureId == -1 || m_textures.find(textureId) == m_textures.end())
  {
    textureId = reserveTextureSlot();
  }

  if (textureId >= getMaximumNumberOfTextures())
  {
    LOGE("Texture index %u exceeds maximum capacity of %u\n", textureId,
         getMaximumNumberOfTextures());
    textureId = -1;
    return false;
  }

  // Cleanup existing image at this slot (standard overwrite logic)
  nvvk::Image& slot = m_textures[textureId];
  if (slot.image != VK_NULL_HANDLE)
  {
    LOGD("Found existing texture(Id:%d). Destroying it to make room "
         "for new "
         "texture\n",
         textureId);
    destroyTextureImage(slot);
  }

  nvvk::Image texture = createImageFromRaw(
      image, m_context_manager->getStagingUploader(), !image.isData);
  NVVK_DBG_NAME(texture.image);
  VkSamplerCreateInfo sampler{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                              .magFilter = VK_FILTER_LINEAR,
                              .minFilter = VK_FILTER_LINEAR};
  if (texture.mipLevels > 1)
  {
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.maxLod = VK_LOD_CLAMP_NONE;
    sampler.anisotropyEnable = m_maxAnisotropy > 1.0f;
    sampler.maxAnisotropy = m_maxAnisotropy;
    m_pendingMipmaps.push_back(textureId);
    m_uploadsPending = true;
  }
  NVVK_CHECK(m_samplerPool.acquireSampler(texture.descriptor.sampler, sampler));

  m_textures[textureId] = texture;
  return true;
}

/**********************************************************/
bool VulkanSceneAssetManager::canGenerateMipmaps(VkFormat format) const
/**********************************************************/
{
  VkFormatProperties properties{};
  vkGetPhysicalDeviceFormatProperties(m_context_manager->getPhysicalDevice(),
                                      format, &properties);
  constexpr VkFormatFeatureFlags needed =
      VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
      VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
  return (properties.optimalTilingFeatures & needed) == needed;
}

/**********************************************************/
void VulkanSceneAssetManager::generateMipmaps(VkCommandBuffer cmd)
/**********************************************************/
{
  for (const TextureID id : m_pendingMipmaps)
  {
    const auto it = m_textures.find(id);
    if (it == m_textures.end() || it->second.mipLevels <= 1)
    {
      continue;  // Destroyed or replaced in the meantime
    }
    const nvvk::Image& texture = it->second;
    nvvk::cmdGenerateMipmaps(
        cmd, texture.image, {texture.extent.width, texture.extent.height},
        texture.mipLevels, 1, texture.descriptor.imageLayout);
  }
  m_pendingMipmaps.clear();
}

/**********************************************************/
bool VulkanSceneAssetManager::addAndUploadTexture(const core::Image& image,
                                                  TextureID& textureId,
                                                  bool immediate)
/**********************************************************/
{
  if (registerTexture(image, textureId))
  {
    if (immediate)
    {
      updateTextureDescriptorSets({static_cast<uint32_t>(textureId)});
    }
    return true;
  }
  return false;
}

/**********************************************************/
void VulkanSceneAssetManager::updateTextureDescriptorSets(
    const std::vector<uint32_t>& indices)
/**********************************************************/
{
  if (indices.empty())
  {
    return;
  }

  nvvk::WriteSetContainer write{};
  for (uint32_t index : indices)
  {
    auto it = m_textures.find(index);
    if (it != m_textures.end() && it->second.image != VK_NULL_HANDLE)
    {
      auto write_set =
          m_descPack.makeWrite(shaderio::BindGlobal::eTextures, 0, index, 1);
      write.append(write_set, it->second);
    }
  }

  if (write.size() > 0)
  {
    vkUpdateDescriptorSets(m_context_manager->getDevice(), write.size(),
                           write.data(), 0, nullptr);
  }
}

/**********************************************************/
void VulkanSceneAssetManager::uploadTextures()
/**********************************************************/
{
  if (m_textures.empty())
    return;

  std::vector<uint32_t> allIndices;
  allIndices.reserve(m_textures.size());
  for (const auto& [id, _] : m_textures)
  {
    allIndices.push_back(id);
  }
  updateTextureDescriptorSets(allIndices);
}

/**********************************************************/
uint64_t VulkanSceneAssetManager::getTextureHandle(TextureID id)
/**********************************************************/
{
  if (m_textures.find(id) == m_textures.end())
  {
    return 0;
  }

  auto& tex = m_textures.at(id);
  if (tex.cachedDesriptor == VK_NULL_HANDLE)
  {
    if (tex.descriptor.imageView == VK_NULL_HANDLE ||
        tex.descriptor.sampler == VK_NULL_HANDLE)
      return 0;

    tex.cachedDesriptor = ImGui_ImplVulkan_AddTexture(
        tex.descriptor.sampler, tex.descriptor.imageView,
        tex.descriptor.imageLayout);
  }
  return reinterpret_cast<uint64_t>(tex.cachedDesriptor);
}

// -------------------------------------------------------------------------
// Geometry & Buffer Management
// -------------------------------------------------------------------------

/**********************************************************/
IDeviceAssets::BufferHandle
VulkanSceneAssetManager::upload(const std::span<const uint8_t>& data)
/**********************************************************/
{
  nvvk::Buffer bData;
  createBuffer(bData, data, meshBufferUsage);

  uint32_t bufferIndex;

  // Check if we can recycle a previously destroyed slot
  if (!m_freeBufferIndices.empty())
  {
    bufferIndex = m_freeBufferIndices.back();
    m_freeBufferIndices.pop_back();
    m_data.bDatas[bufferIndex] = bData;
  }
  else
  {
    // No free slots, grow the vector
    bufferIndex = static_cast<uint32_t>(m_data.bDatas.size());
    m_data.bDatas.push_back(bData);
  }

  return {bData.address, bufferIndex};
}

/**********************************************************/
void VulkanSceneAssetManager::destroyBuffer(BufferID id)
/**********************************************************/
{
  // Safety check to prevent out-of-bounds or double-free
  if (id >= m_data.bDatas.size() || m_data.bDatas[id].buffer == VK_NULL_HANDLE)
  {
    return;
  }
  nvvk::Buffer& buffer = m_data.bDatas[id];
  destroyBuffer(buffer);
  buffer = {};
  m_freeBufferIndices.push_back(id);
}
/**********************************************************/
void VulkanSceneAssetManager::linkMeshToBuffer(MeshID meshId,
                                               BufferID bufferIndex)
/**********************************************************/
{
  // Validate the BufferID exists
  if (bufferIndex >= m_data.bDatas.size())
  {
    LOGD("linkMeshToBuffer: Attempting to link Mesh %u to non-existent Buffer "
         "%u. (Total buffers: %zu)",
         meshId, bufferIndex, m_data.bDatas.size());
    return;
  }

  // Handle Conflicts & Placement
  auto [it, inserted] =
      m_data.meshToBufferIndex.try_emplace(meshId, bufferIndex);

  if (!inserted)
  {
    if (it->second != bufferIndex)
    {
      LOGD("linkMeshToBuffer: Mesh %u is already linked to Buffer %u. "
           "Re-mapping to Buffer %u.\n",
           meshId, it->second, bufferIndex);
      it->second = bufferIndex;
    }
  }
}

/**********************************************************/
void VulkanSceneAssetManager::uploadSceneResoures(
    const std::vector<shaderio::MeshPrimitive>& meshes,
    const std::vector<shaderio::Instance>& instances,
    const std::vector<shaderio::Material>& materials)
/**********************************************************/
{
  assert(m_cmd != VK_NULL_HANDLE && "Did you call beginUploading() first?");
  clearSceneBuffers();
  createSceneBuffers(meshes, instances, materials);
  uploadTextures();
}

/**********************************************************/
const nvvk::Buffer&
VulkanSceneAssetManager::getBufferFromIndex(MeshID meshIndex) const
/**********************************************************/
{
  assert(meshIndex < m_data.meshToBufferIndex.size());
  uint32_t bufferIndex = m_data.meshToBufferIndex.at(meshIndex);
  return m_data.bDatas[bufferIndex];
}

// -------------------------------------------------------------------------
// Scene Updates (Dynamic)
// -------------------------------------------------------------------------

/**********************************************************/
void VulkanSceneAssetManager::update(
    const std::vector<shaderio::MeshPrimitive>& meshes)
/**********************************************************/
{
  assert(m_cmd != VK_NULL_HANDLE && "Did you call beginUploading() first?");
  updateBuffer(m_data.bMeshes, std::span(meshes));
  setMeshletCounts(meshes);
}

/**********************************************************/
void VulkanSceneAssetManager::queueInstances(
    const std::vector<shaderio::Instance>& instances)
/**********************************************************/
{
  m_pendingInstances = instances;
  m_uploadsPending = true;
}

/**********************************************************/
void VulkanSceneAssetManager::queueMaterials(
    const std::vector<shaderio::Material>& materials)
/**********************************************************/
{
  m_pendingMaterials = materials;
  m_uploadsPending = true;
}

/**********************************************************/
VkDeviceAddress
VulkanSceneAssetManager::update(VkCommandBuffer cmd,
                                const shaderio::SceneInfo& sceneInfo) const
/**********************************************************/
{
  NVVK_DBG_SCOPE(cmd);
  const shaderio::SceneResources resources = {
      .instances =
          reinterpret_cast<shaderio::Instance*>(m_data.bInstances.address),
      .meshes =
          reinterpret_cast<shaderio::MeshPrimitive*>(m_data.bMeshes.address),
      .materials =
          reinterpret_cast<shaderio::Material*>(m_data.bMaterials.address),
      .meshletRefs = reinterpret_cast<shaderio::GlobalMeshletRef*>(
          m_data.bMeshletRefs.address),
      .visibleMeshlets = reinterpret_cast<shaderio::VisibleMeshlets*>(
          m_data.bVisibleMeshlets.address),
      .visibleMeshletRefs = reinterpret_cast<shaderio::GlobalMeshletRef*>(
          m_data.bVisibleMeshlets.address + sizeof(shaderio::VisibleMeshlets)),
      .meshletRefCount = m_data.meshletRefCount,
  };
  // All frames in flight share these buffers, and every shader stage reads them
  nvvk::cmdMemoryBarrier(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                         VK_ACCESS_2_MEMORY_WRITE_BIT,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT);
  vkCmdUpdateBuffer(cmd, m_data.bSceneInfo.buffer, 0,
                    sizeof(shaderio::SceneInfo), &sceneInfo);
  vkCmdUpdateBuffer(cmd, m_data.bSceneResources.buffer, 0,
                    sizeof(shaderio::SceneResources), &resources);
  nvvk::cmdMemoryBarrier(cmd, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT,
                         VK_ACCESS_2_MEMORY_READ_BIT);
  return m_data.bSceneInfo.address;
}

/**********************************************************/
VkDeviceAddress VulkanSceneAssetManager::getSceneResources() const
/**********************************************************/
{
  return m_data.bSceneResources.address;
}

// -------------------------------------------------------------------------
// Internal Helpers (Resource Creation)
// -------------------------------------------------------------------------

/**********************************************************/
void VulkanSceneAssetManager::createDesctriptorLayout()
/**********************************************************/
{
  VkDevice device = m_context_manager->getDevice();
  uint32_t maxTextures = getMaximumNumberOfTextures();

  nvvk::DescriptorBindings bindings;
  bindings.addBinding(
      {.binding = shaderio::BindGlobal::eTextures,
       .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
       .descriptorCount = maxTextures,
       .stageFlags = VK_SHADER_STAGE_ALL},
      VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
          VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT |
          VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT);

  m_descPack.init(bindings, device, 1,
                  VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT,
                  VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT |
                      VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
                  maxTextures, &maxTextures);
}

/**********************************************************/
void VulkanSceneAssetManager::createSceneBuffers(
    const std::vector<shaderio::MeshPrimitive>& meshes,
    const std::vector<shaderio::Instance>& instances,
    const std::vector<shaderio::Material>& materials)
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  createBuffer(m_data.bMeshes, std::span(meshes), storageUsage);
  m_pendingInstances.reset();
  m_pendingMaterials.reset();
  createBuffer(m_data.bInstances, std::span(instances), storageUsage);
  createBuffer(m_data.bMaterials, std::span(materials), storageUsage);
  setMeshletCounts(meshes);
  setInstanceMeshes(instances);
  // Filled by update() in every frame, before anything reads them
  allocBuffer(m_data.bSceneInfo, sizeof(shaderio::SceneInfo), uniformUsage);
  NVVK_DBG_NAME(m_data.bSceneInfo.buffer);
  allocBuffer(m_data.bSceneResources, sizeof(shaderio::SceneResources),
              uniformUsage);
  NVVK_DBG_NAME(m_data.bSceneResources.buffer);
}

/**********************************************************/
void VulkanSceneAssetManager::clearSceneBuffers()
/**********************************************************/
{
  destroyBuffer(m_data.bSceneInfo);
  destroyBuffer(m_data.bSceneResources);
  destroyBuffer(m_data.bMeshes);
  destroyBuffer(m_data.bMaterials);
  destroyBuffer(m_data.bInstances);
  destroyBuffer(m_data.bMeshletRefs);
  destroyBuffer(m_data.bVisibleMeshlets);
  m_data.meshletRefCount = 0;
  m_listedMeshletCounts.clear();
}

/**********************************************************/
void VulkanSceneAssetManager::setMeshletCounts(
    const std::vector<shaderio::MeshPrimitive>& meshes)
/**********************************************************/
{
  m_meshletCounts.clear();
  m_meshletCounts.reserve(meshes.size());
  for (const shaderio::MeshPrimitive& mesh : meshes)
  {
    m_meshletCounts.push_back(mesh.meshlet.meshlets.count);
  }
}

/**********************************************************/
void VulkanSceneAssetManager::setInstanceMeshes(
    const std::vector<shaderio::Instance>& instances)
/**********************************************************/
{
  m_instanceMeshes.clear();
  m_instanceMeshes.reserve(instances.size());
  for (const shaderio::Instance& instance : instances)
  {
    m_instanceMeshes.push_back(instance.meshIndex);
  }
}

/**********************************************************/
void VulkanSceneAssetManager::updateMeshletRefs()
/**********************************************************/
{
  std::vector<uint32_t> counts;
  counts.reserve(m_instanceMeshes.size());
  size_t total = 0;
  for (uint32_t mesh : m_instanceMeshes)
  {
    counts.push_back(m_meshletCounts[mesh]);
    total += counts.back();
  }
  if (counts == m_listedMeshletCounts)
  {
    return;
  }

  std::vector<shaderio::GlobalMeshletRef> refs;
  refs.reserve(total);
  for (uint32_t instance = 0; instance < counts.size(); ++instance)
  {
    for (uint32_t meshlet = 0; meshlet < counts[instance]; ++meshlet)
    {
      refs.push_back({instance, meshlet});
    }
  }
  updateBuffer(m_data.bMeshletRefs, std::span(refs));
  m_data.meshletRefCount = static_cast<uint32_t>(refs.size());
  m_listedMeshletCounts = std::move(counts);
  createVisibleMeshlets();
}

/**********************************************************/
void VulkanSceneAssetManager::createVisibleMeshlets()
/**********************************************************/
{
  // The old list can refer to instances and meshlets that are gone. Starting
  // empty only means that the next depth pass draws nothing.
  destroyBuffer(m_data.bVisibleMeshlets);
  allocBuffer(m_data.bVisibleMeshlets,
              sizeof(shaderio::VisibleMeshlets) +
                  m_data.meshletRefCount * sizeof(shaderio::GlobalMeshletRef),
              storageUsage | VK_BUFFER_USAGE_2_INDIRECT_BUFFER_BIT);
  NVVK_DBG_NAME(m_data.bVisibleMeshlets.buffer);
  const std::array empty{shaderio::VisibleMeshlets{0, 1, 1, 0}};
  NVVK_CHECK(m_context_manager->getStagingUploader().appendBuffer(
      m_data.bVisibleMeshlets, 0,
      std::span<const shaderio::VisibleMeshlets>(empty), m_uploadState));
}

/**********************************************************/
void VulkanSceneAssetManager::allocBuffer(nvvk::Buffer& buffer, size_t bytes,
                                          VkBufferUsageFlags2KHR usage)
/**********************************************************/
{
  m_context_manager->getAllocator().createBuffer(buffer, bytes, usage);
}

/**********************************************************/
void VulkanSceneAssetManager::destroyBuffer(nvvk::Buffer& buffer)
/**********************************************************/
{
  if (buffer.isAllocated())
  {
    m_retiredBuffers.push_back({buffer, m_uploadState});
    buffer = {};
    m_uploadsPending = true;
  }
}

/**********************************************************/
template <typename T>
void VulkanSceneAssetManager::createBuffer(nvvk::Buffer& buffer,
                                           const std::span<T>& dataSpan,
                                           VkBufferUsageFlags2KHR usage)
/**********************************************************/
{
  allocBuffer(buffer, std::max(dataSpan.size_bytes(), sizeof(T)), usage);
  NVVK_DBG_NAME(buffer.buffer);
  NVVK_CHECK(m_context_manager->getStagingUploader().appendBuffer(
      buffer, 0, dataSpan, m_uploadState));
  m_uploadsPending = true;
}

/**********************************************************/
template <typename T>
void VulkanSceneAssetManager::updateBuffer(nvvk::Buffer& buffer,
                                           std::span<T>&& dataSpan)
/**********************************************************/
{
  if (dataSpan.empty())
  {
    return;
  }
  if (buffer.bufferSize != dataSpan.size_bytes())
  {
    destroyBuffer(buffer);
    allocBuffer(buffer, dataSpan.size_bytes(), storageUsage);
  }
  assert(!(dataSpan.empty() || buffer.buffer == VK_NULL_HANDLE));
  NVVK_CHECK(m_context_manager->getStagingUploader().appendBuffer(
      buffer, 0, dataSpan, m_uploadState));
};

/**********************************************************/
nvvk::Image VulkanSceneAssetManager::createImageFromRaw(
    const core::Image& raw, nvvk::StagingUploader& staging, bool sRgb)
/**********************************************************/
{
  assert(raw.isValid());
  VkImageCreateInfo imageInfo = DEFAULT_VkImageCreateInfo;
  imageInfo.extent = {uint32_t(raw.width), uint32_t(raw.height), 1};
  imageInfo.usage =
      VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

  switch (raw.format)
  {
    case core::ImageFormat::RGBA8_UNORM:
      imageInfo.format =
          sRgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
      break;
    case core::ImageFormat::RGBA32_SFLOAT:
      imageInfo.format = VK_FORMAT_R32G32B32A32_SFLOAT;
      break;
    case core::ImageFormat::DEPTH32_SFLOAT:
      imageInfo.format = VK_FORMAT_D32_SFLOAT;
      imageInfo.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
      break;
    default:
      assert(false);
      return {};
  }

  if (raw.mipmaps && canGenerateMipmaps(imageInfo.format))
  {
    imageInfo.mipLevels = nvvk::mipLevels(imageInfo.extent);
    imageInfo.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  }

  VkImageViewCreateInfo viewInfo = DEFAULT_VkImageViewCreateInfo;
  viewInfo.format = imageInfo.format;

  viewInfo.subresourceRange.aspectMask =
      (raw.format == core::ImageFormat::DEPTH32_SFLOAT)
          ? VK_IMAGE_ASPECT_DEPTH_BIT
          : VK_IMAGE_ASPECT_COLOR_BIT;

  nvvk::Image texture;
  NVVK_CHECK(staging.getResourceAllocator()->createImage(texture, imageInfo,
                                                         viewInfo));

  const std::span<const uint8_t> dataSpan(raw.pixels.data(), raw.pixels.size());

  VkImageLayout finalLayout =
      (raw.format == core::ImageFormat::DEPTH32_SFLOAT)
          ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
          : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  NVVK_CHECK(staging.appendImage(texture, dataSpan, finalLayout));
  return texture;
}

}  // namespace vkb
