#include "light_resource_manager.hpp"

#include <cstring>
#include <exception>
#include <span>
#include <stdexcept>
#include <utility>

#include "core/logger.hpp"
#include "core/timers.hpp"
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
void LightResourceManager::init(std::shared_ptr<IDeviceAssets> deviceResources,
                                Scene& scene, ChangeCallback onChanged)
/**********************************************************/
{
  m_deviceResources = std::move(deviceResources);
  m_scene = &scene;
  m_onChanged = std::move(onChanged);
}

/**********************************************************/
void LightResourceManager::clear()
/**********************************************************/
{
  m_pendingEnvmap.reset();
  m_envmapSourcePath.clear();
  m_lightmapMeshes.clear();
  m_lightmapSourceMeshes.clear();
  m_lightmapTextures.clear();
}

/**********************************************************/
void LightResourceManager::queueEnvmap(const std::filesystem::path& filename,
                                       float scale, float rotation)
/**********************************************************/
{
  m_envmapSourcePath = filename;
  m_pendingEnvmap.emplace(filename, scale, rotation);
}

/**********************************************************/
void LightResourceManager::prepareSceneInfo(
    shaderio::SceneInfo& sceneInfo) const
/**********************************************************/
{
  sceneInfo.light.totalSkyPower =
      LightDataProcessor::computeSkyLightContribution(
          sceneInfo.light.skySimpleParam);
}

/**********************************************************/
const core::Image& LightResourceManager::envmapImage() const noexcept
/**********************************************************/
{
  return m_envmapImage;
}

/**********************************************************/
const std::filesystem::path&
LightResourceManager::envmapSourcePath() const noexcept
/**********************************************************/
{
  return m_envmapSourcePath;
}

/**********************************************************/
void LightResourceManager::uploadLights(LightChangedBitMask mask)
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  shaderio::SceneInfo& sceneInfo = m_scene->sceneInfo;

  if (mask & LightChangedBitMask::EnvmapChanged)
    sceneInfo.light.totalSkyPower =
        LightDataProcessor::computeSkyLightContribution(
            sceneInfo.light.skySimpleParam);

  if ((mask & LightChangedBitMask::EnvmapChanged) && m_pendingEnvmap)
  {
    const EnvmapInfo& envmapInfo =
        m_lights.loadEnvmap(m_pendingEnvmap->filepath, m_pendingEnvmap->scale,
                            m_pendingEnvmap->rotation);
    m_lights.uploadEnvmap(envmapInfo, m_deviceResources,
                          sceneInfo.light.envmapLight);
    m_envmapImage = envmapInfo.image;
    m_envmapImage.textureId = sceneInfo.light.envmapLight.envTextureIdx;
    m_pendingEnvmap.reset();
  }

  if (mask & LightChangedBitMask::AreaLightChanged)
    m_lights.uploadAreaLights(*m_scene, m_deviceResources,
                              sceneInfo.light.areaLight);

  if (mask & LightChangedBitMask::PunctualLightChanged)
    m_lights.uploadPunctualLights(*m_scene, m_deviceResources,
                                  sceneInfo.light.punctual);
}

/**********************************************************/
const shaderio::MeshPrimitive&
LightResourceManager::lightmapSourceMesh(MeshID index) const
/**********************************************************/
{
  auto it = m_lightmapSourceMeshes.find(index);
  return it != m_lightmapSourceMeshes.end() ? it->second
                                            : m_scene->meshes.at(index);
}

/**********************************************************/
void LightResourceManager::notifyChanged(bool geometryChanged)
/**********************************************************/
{
  if (m_onChanged)
    m_onChanged(geometryChanged);
}

/**********************************************************/
void LightResourceManager::installLightmapMeshes(
    std::vector<LightmapMeshUpload> meshes)
/**********************************************************/
{
  Scene& scene = *m_scene;
  if (meshes.empty())
    throw std::invalid_argument("No lightmap meshes to install");
  std::vector<bool> meshSeen(scene.meshes.size());
  bool geometryChanged = false;
  for (const auto& upload : meshes)
  {
    if (upload.meshIndex >= meshSeen.size() || meshSeen[upload.meshIndex] ||
        upload.payload.primitives.size() != 1 ||
        upload.payload.rawBuffer.empty() ||
        upload.payload.primitives[0].triMesh.lightmapUvs.count == 0)
      throw std::invalid_argument("Invalid generated lightmap mesh");
    meshSeen[upload.meshIndex] = true;
    const auto& previous = scene.meshes[upload.meshIndex];
    if (!geometryChanged &&
        (previous.rawBufferIndex >= scene.meshData.size() ||
         !sameGeometry(previous, scene.meshData[previous.rawBufferIndex],
                       upload.payload.primitives.front(),
                       upload.payload.rawBuffer)))
      geometryChanged = true;
  }
  auto newMeshes = scene.meshes;
  std::vector<IDeviceAssets::BufferHandle> buffers;
  buffers.reserve(meshes.size());
  scene.meshData.reserve(scene.meshData.size() + meshes.size());

  bool metadataStaged = false;
  bool endingUpload = false;
  m_deviceResources->beginUploading();
  try
  {
    for (auto& upload : meshes)
    {
      auto buffer = m_deviceResources->upload(upload.payload.rawBuffer);
      if (!buffer.isValid())
        throw std::runtime_error("Failed to upload generated lightmap mesh");
      buffers.push_back(buffer);
      auto mesh = upload.payload.primitives.front();
      auto previous = m_lightmapMeshes.find(upload.meshIndex);
      mesh.rawBufferIndex =
          previous == m_lightmapMeshes.end()
              ? uint32_t(scene.meshData.size() + buffers.size() - 1)
              : previous->second.rawBufferIndex;
      mesh.buffer = {.address = buffer.address};
      newMeshes[upload.meshIndex] = mesh;
    }
    // New buffer indices must be contiguous even when some meshes are
    // replacements.
    uint32_t nextRaw = uint32_t(scene.meshData.size());
    for (auto& upload : meshes)
      if (!m_lightmapMeshes.contains(upload.meshIndex))
        newMeshes[upload.meshIndex].rawBufferIndex = nextRaw++;
    metadataStaged = true;
    m_deviceResources->update(newMeshes);
    endingUpload = true;
    m_deviceResources->endUploading();
  }
  catch (...)
  {
    if (endingUpload)
      std::throw_with_nested(
          std::runtime_error("Lightmap upload completion failed; restart the "
                             "renderer before continuing"));
    m_deviceResources->endUploading();
    if (metadataStaged)
    {
      m_deviceResources->beginUploading();
      m_deviceResources->update(scene.meshes);
      m_deviceResources->endUploading();
    }
    for (const auto& buffer : buffers)
      m_deviceResources->destroyBuffer(buffer.id);
    throw;
  }

  for (size_t i = 0; i < meshes.size(); ++i)
  {
    auto& upload = meshes[i];
    m_lightmapSourceMeshes.try_emplace(upload.meshIndex,
                                       scene.meshes[upload.meshIndex]);
    auto previous = m_lightmapMeshes.find(upload.meshIndex);
    if (previous == m_lightmapMeshes.end())
      scene.meshData.push_back(std::move(upload.payload.rawBuffer));
    else
    {
      scene.meshData[previous->second.rawBufferIndex] =
          std::move(upload.payload.rawBuffer);
      m_deviceResources->destroyBuffer(previous->second.bufferId);
    }
    m_deviceResources->linkMeshToBuffer(upload.meshIndex, buffers[i].id);
    m_lightmapMeshes[upload.meshIndex] = {
        newMeshes[upload.meshIndex].rawBufferIndex, buffers[i].id};
  }
  scene.meshes = std::move(newMeshes);
  notifyChanged(geometryChanged);
}

/**********************************************************/
void LightResourceManager::installLightmapTextures(
    std::vector<LightmapTextureUpload> textures)
/**********************************************************/
{
  Scene& scene = *m_scene;
  std::vector<bool> instanceSeen(scene.instances.size());
  for (const auto& upload : textures)
  {
    if (upload.instanceIndex >= instanceSeen.size() ||
        instanceSeen[upload.instanceIndex] ||
        scene.instances[upload.instanceIndex].meshIndex >=
            scene.meshes.size() ||
        !m_lightmapMeshes.contains(
            scene.instances[upload.instanceIndex].meshIndex) ||
        upload.image.width == 0 || upload.image.height == 0 ||
        upload.image.format != core::ImageFormat::RGBA32_SFLOAT ||
        upload.image.pixels.size() != size_t(upload.image.width) *
                                          upload.image.height * 4 *
                                          sizeof(float))
      throw std::invalid_argument("Invalid per-instance lightmap texture");
    instanceSeen[upload.instanceIndex] = true;
  }

  auto newInstances = scene.instances;
  for (auto& instance : newInstances)
    instance.lightmapTextureIndex = 0;
  std::vector<TextureID> newTextures;
  newTextures.reserve(textures.size());
  bool metadataStaged = false;
  bool endingUpload = false;
  m_deviceResources->beginUploading();
  try
  {
    for (auto& upload : textures)
    {
      TextureID id = m_deviceResources->reserveTextureSlot();
      newTextures.push_back(id);
      if (!m_deviceResources->addAndUploadTexture(upload.image, id, true) ||
          id != newTextures.back())
        throw std::runtime_error("Failed to upload lightmap texture");
      newInstances[upload.instanceIndex].lightmapTextureIndex = id;
    }
    metadataStaged = true;
    m_deviceResources->queueInstances(newInstances);
    endingUpload = true;
    m_deviceResources->endUploading();
  }
  catch (...)
  {
    if (endingUpload)
      std::throw_with_nested(
          std::runtime_error("Lightmap upload completion failed; restart the "
                             "renderer before continuing"));
    m_deviceResources->endUploading();
    if (metadataStaged)
    {
      m_deviceResources->beginUploading();
      m_deviceResources->queueInstances(scene.instances);
      m_deviceResources->endUploading();
    }
    for (TextureID id : newTextures)
      (void) m_deviceResources->destroyTexture(id);
    throw;
  }

  for (TextureID id : m_lightmapTextures)
    (void) m_deviceResources->destroyTexture(id);
  m_lightmapTextures = std::move(newTextures);
  scene.instances = std::move(newInstances);
  notifyChanged(false);
}

}  // namespace scene
