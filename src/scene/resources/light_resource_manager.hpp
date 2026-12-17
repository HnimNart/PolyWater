#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

#include "lights/light_data_processor.hpp"
#include "scene.hpp"
#include "scene_resource_types.hpp"

namespace scene
{

enum LightChangedBitMask
{
  NoneChanged = 0,
  EnvmapChanged = (1 << 0),
  AreaLightChanged = (1 << 1),
  PunctualLightChanged = (1 << 2),
  All = (EnvmapChanged | AreaLightChanged | PunctualLightChanged)
};

struct LightmapMeshUpload
{
  MeshID meshIndex;
  OptimizedPayload payload;
};

struct LightmapTextureUpload
{
  InstanceID instanceIndex;
  core::Image image;
};

class LightResourceManager
{
public:
  using ChangeCallback = std::function<void(bool geometryChanged)>;

  void init(std::shared_ptr<IDeviceAssets> deviceResources, Scene& scene,
            ChangeCallback onChanged);
  void clear();

  void queueEnvmap(const std::filesystem::path& filename, float scale,
                   float rotation);
  void uploadLights(LightChangedBitMask mask);
  void prepareSceneInfo(shaderio::SceneInfo& sceneInfo) const;

  const core::Image& envmapImage() const noexcept;
  const std::filesystem::path& envmapSourcePath() const noexcept;
  const shaderio::MeshPrimitive& lightmapSourceMesh(MeshID index) const;

  void installLightmapMeshes(std::vector<LightmapMeshUpload> meshes);
  void installLightmapTextures(std::vector<LightmapTextureUpload> textures);

private:
  struct PendingEnvMap
  {
    std::filesystem::path filepath;
    float scale = 1.0f;
    float rotation = 0.0f;
  };

  struct GeneratedMesh
  {
    uint32_t rawBufferIndex;
    IDeviceAssets::BufferID bufferId;
  };

  void notifyChanged(bool geometryChanged);

  Scene* m_scene = nullptr;
  std::shared_ptr<IDeviceAssets> m_deviceResources;
  ChangeCallback m_onChanged;
  LightDataProcessor m_lights;
  std::optional<PendingEnvMap> m_pendingEnvmap;
  std::filesystem::path m_envmapSourcePath;
  core::Image m_envmapImage{};

  std::unordered_map<MeshID, GeneratedMesh> m_lightmapMeshes;
  std::unordered_map<MeshID, shaderio::MeshPrimitive> m_lightmapSourceMeshes;
  std::vector<TextureID> m_lightmapTextures;
};

}  // namespace scene
