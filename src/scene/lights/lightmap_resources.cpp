#include <cstring>
#include <exception>
#include <span>
#include <stdexcept>

#include "../scene_resources.hpp"
#include "rhi_definitions.hpp"

namespace scene
{
namespace
{
std::span<const uint8_t> geometryRange(const std::vector<uint8_t>& data,
                                       uint32_t offset, uint32_t count,
                                       size_t stride, size_t elementSize)
{
  if (count == 0 || stride < elementSize || offset > data.size() ||
      data.size() - offset < elementSize ||
      size_t(count - 1) > (data.size() - offset - elementSize) / stride)
    return {};
  return {data.data() + offset, size_t(count - 1) * stride + elementSize};
}

bool sameGeometry(const shaderio::MeshPrimitive& oldMesh,
                  const std::vector<uint8_t>& oldData,
                  const shaderio::MeshPrimitive& newMesh,
                  const std::vector<uint8_t>& newData)
{
  const auto& a = oldMesh.triMesh;
  const auto& b = newMesh.triMesh;
  if (oldMesh.indexType != newMesh.indexType ||
      a.indices.count != b.indices.count ||
      a.positions.count != b.positions.count ||
      a.positions.byteStride != b.positions.byteStride)
    return false;

  size_t indexSize;
  switch (oldMesh.indexType)
  {
    case IndexType8:
      indexSize = 1;
      break;
    case IndexType16:
      indexSize = 2;
      break;
    case IndexType32:
      indexSize = 4;
      break;
    default:
      return false;
  }
  const auto oldIndices = geometryRange(oldData, a.indices.offset,
                                        a.indices.count, indexSize, indexSize);
  const auto newIndices = geometryRange(newData, b.indices.offset,
                                        b.indices.count, indexSize, indexSize);
  if (oldIndices.empty() || newIndices.size() != oldIndices.size() ||
      std::memcmp(oldIndices.data(), newIndices.data(), oldIndices.size()) != 0)
    return false;

  constexpr size_t positionSize = 3 * sizeof(float);
  const auto oldPositions =
      geometryRange(oldData, a.positions.offset, a.positions.count,
                    a.positions.byteStride, positionSize);
  const auto newPositions =
      geometryRange(newData, b.positions.offset, b.positions.count,
                    b.positions.byteStride, positionSize);
  // Comparing the intervening vertex attributes can cause harmless rebuilds.
  return !oldPositions.empty() && oldPositions.size() == newPositions.size() &&
         std::memcmp(oldPositions.data(), newPositions.data(),
                     oldPositions.size()) == 0;
}
}  // namespace

/**********************************************************/
const shaderio::MeshPrimitive&
SceneResourcesManager::lightmapSourceMesh(MeshID index) const
/**********************************************************/
{
  auto it = m_lightmapSourceMeshes.find(index);
  return it != m_lightmapSourceMeshes.end()
             ? it->second
             : m_scene_resources.meshes.at(index);
}

/**********************************************************/
void SceneResourcesManager::installLightmaps(
    std::vector<LightmapMeshUpload> meshes,
    std::vector<LightmapTextureUpload> textures)
/**********************************************************/
{
  if (meshes.empty() || textures.empty())
    throw std::invalid_argument("No lightmap meshes or textures to install");
  std::vector<bool> meshSeen(m_scene_resources.meshes.size());
  std::vector<bool> instanceSeen(m_scene_resources.instances.size());
  bool geometryChanged = false;
  for (const auto& upload : meshes)
  {
    if (upload.meshIndex >= meshSeen.size() || meshSeen[upload.meshIndex] ||
        upload.payload.primitives.size() != 1 ||
        upload.payload.rawBuffer.empty() ||
        upload.payload.primitives[0].triMesh.lightmapUvs.count == 0)
      throw std::invalid_argument("Invalid generated lightmap mesh");
    meshSeen[upload.meshIndex] = true;
    const auto& previous = m_scene_resources.meshes[upload.meshIndex];
    if (!geometryChanged &&
        (previous.rawBufferIndex >= m_scene_resources.meshData.size() ||
         !sameGeometry(
             previous, m_scene_resources.meshData[previous.rawBufferIndex],
             upload.payload.primitives.front(), upload.payload.rawBuffer)))
      geometryChanged = true;
  }
  for (const auto& upload : textures)
  {
    if (upload.instanceIndex >= instanceSeen.size() ||
        instanceSeen[upload.instanceIndex] ||
        m_scene_resources.instances[upload.instanceIndex].meshIndex >=
            meshSeen.size() ||
        !meshSeen[m_scene_resources.instances[upload.instanceIndex]
                      .meshIndex] ||
        upload.image.width == 0 || upload.image.height == 0 ||
        upload.image.format != core::ImageFormat::RGBA32_SFLOAT ||
        upload.image.pixels.size() != size_t(upload.image.width) *
                                          upload.image.height * 4 *
                                          sizeof(float))
      throw std::invalid_argument("Invalid per-instance lightmap texture");
    instanceSeen[upload.instanceIndex] = true;
  }

  auto newMeshes = m_scene_resources.meshes;
  auto newInstances = m_scene_resources.instances;
  for (auto& instance : newInstances)
    instance.lightmapTextureIndex = 0;
  std::vector<IDeviceAssets::BufferHandle> buffers;
  std::vector<TextureID> newTextures;
  buffers.reserve(meshes.size());
  newTextures.reserve(textures.size());
  m_scene_resources.meshData.reserve(m_scene_resources.meshData.size() +
                                     meshes.size());

  bool metadataStaged = false;
  bool endingUpload = false;
  m_device_resources->beginUploading();
  try
  {
    for (auto& upload : meshes)
    {
      auto buffer = m_device_resources->upload(upload.payload.rawBuffer);
      if (!buffer.isValid())
        throw std::runtime_error("Failed to upload generated lightmap mesh");
      buffers.push_back(buffer);
      auto mesh = upload.payload.primitives.front();
      auto previous = m_lightmapMeshes.find(upload.meshIndex);
      mesh.rawBufferIndex =
          previous == m_lightmapMeshes.end()
              ? uint32_t(m_scene_resources.meshData.size() + buffers.size() - 1)
              : previous->second.rawBufferIndex;
      mesh.buffer = {.address = buffer.address};
      newMeshes[upload.meshIndex] = mesh;
    }
    // New buffer indices must be contiguous even when some meshes are
    // replacements.
    uint32_t nextRaw = uint32_t(m_scene_resources.meshData.size());
    for (auto& upload : meshes)
      if (!m_lightmapMeshes.contains(upload.meshIndex))
        newMeshes[upload.meshIndex].rawBufferIndex = nextRaw++;
    for (auto& upload : textures)
    {
      TextureID id = m_device_resources->reserveTextureSlot();
      newTextures.push_back(id);
      if (!m_device_resources->addAndUploadTexture(upload.image, id, true) ||
          id != newTextures.back())
        throw std::runtime_error("Failed to upload lightmap texture");
      newInstances[upload.instanceIndex].lightmapTextureIndex = id;
    }
    metadataStaged = true;
    m_device_resources->update(newMeshes);
    m_device_resources->update(newInstances);
    endingUpload = true;
    m_device_resources->endUploading();
  }
  catch (...)
  {
    if (endingUpload)
      std::throw_with_nested(
          std::runtime_error("Lightmap upload completion failed; restart the "
                             "renderer before continuing"));
    m_device_resources->endUploading();
    if (metadataStaged)
    {
      m_device_resources->beginUploading();
      m_device_resources->update(m_scene_resources.meshes);
      m_device_resources->update(m_scene_resources.instances);
      m_device_resources->endUploading();
    }
    for (const auto& buffer : buffers)
      m_device_resources->destroyBuffer(buffer.id);
    for (TextureID id : newTextures)
      (void) m_device_resources->destroyTexture(id);
    throw;
  }

  for (size_t i = 0; i < meshes.size(); ++i)
  {
    auto& upload = meshes[i];
    m_lightmapSourceMeshes.try_emplace(
        upload.meshIndex, m_scene_resources.meshes[upload.meshIndex]);
    auto previous = m_lightmapMeshes.find(upload.meshIndex);
    if (previous == m_lightmapMeshes.end())
      m_scene_resources.meshData.push_back(std::move(upload.payload.rawBuffer));
    else
    {
      m_scene_resources.meshData[previous->second.rawBufferIndex] =
          std::move(upload.payload.rawBuffer);
      m_device_resources->destroyBuffer(previous->second.bufferId);
    }
    m_device_resources->linkMeshToBuffer(upload.meshIndex, buffers[i].id);
    m_lightmapMeshes[upload.meshIndex] = {
        newMeshes[upload.meshIndex].rawBufferIndex, buffers[i].id};
  }
  for (TextureID id : m_lightmapTextures)
    (void) m_device_resources->destroyTexture(id);
  m_lightmapTextures = std::move(newTextures);
  m_scene_resources.meshes = std::move(newMeshes);
  m_scene_resources.instances = std::move(newInstances);
  m_rebuild |= geometryChanged;
  m_dirty = true;
}

}  // namespace scene
