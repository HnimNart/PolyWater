#pragma once

#include <fmt/format.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

#include "core/camera.hpp"
#include "lights/light_manager.hpp"
#include "models/optimizer.hpp"
#include "renderer/interfaces/device_assets_interface.hpp"
#include "scene.hpp"

using InstanceID = uint32_t;
using MaterialID = uint32_t;
using MeshID = IDeviceAssets::MeshID;
using TextureID = IDeviceAssets::TextureID;

enum LightChangedBitMask
{
  NoneChanged = 0,
  EnvmapChanged = (1 << 0),
  AreaLightChanged = (1 << 1),
  PunctualLightChanged = (1 << 2),
  All = (EnvmapChanged | AreaLightChanged | PunctualLightChanged)
};

namespace scene
{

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

class SceneResourcesManager
{
public:
  // --- Lifecycle ---
  SceneResourcesManager() = default;
  void init(std::shared_ptr<IDeviceAssets> deviceResources);
  void clear();

  // --- Asset Loading & Deduplication ---
  std::vector<MeshID> loadModel(const std::string& filename,
                                std::string name = "");
  TextureID addTexture(const std::string& name, const std::string& filename);
  [[nodiscard]] bool destroyTexture(TextureID id);
  void addEnvmap(const std::filesystem::path& filename, float scale = 1.0f,
                 float rotation = 0.0f);

  // Process queued CPU assets and move to GPU
  void finalizeSceneResources();

  // --- Scene Composition ---
  InstanceID addInstance(shaderio::Instance&& instance, std::string name = "");
  MaterialID addMaterial(shaderio::Material&& material, std::string name = "");
  void setSceneInfo(shaderio::SceneInfo sceneInfo);

  // --- Runtime Updates ---
  void update(const CameraPtr& camera);
  void updateSceneInfo(const CameraPtr& camera);

  void onMaterialChange();
  void onLightChange(LightChangedBitMask mask);
  void onTextureChange();
  void onInstanceChange();
  void installLightmaps(std::vector<LightmapMeshUpload> meshes,
                        std::vector<LightmapTextureUpload> textures);
  const shaderio::MeshPrimitive& lightmapSourceMesh(MeshID index) const;

  // --- State Management ---
  /**********************************************************/
  [[nodiscard]] bool requireRebuild() const noexcept
  /**********************************************************/
  {
    return m_rebuild;
  }
  /**********************************************************/
  [[nodiscard]] bool dirty() const noexcept
  /**********************************************************/
  {
    return m_dirty || m_rebuild;
  }
  /**********************************************************/
  [[nodiscard]] bool requireAccelerationUpdate() const noexcept
  /**********************************************************/
  {
    return m_accelerationUpdate;
  }
  /**********************************************************/
  void setDirty(bool val)
  /**********************************************************/
  {
    m_dirty = val;
    if (val)
      m_accelerationUpdate = true;
  }
  /**********************************************************/
  uint64_t contentRevision() const noexcept
  /**********************************************************/
  {
    return m_contentRevision;
  }

  // --- Data Accessors (Mutable) ---
  /**********************************************************/
  Scene& data()
  /**********************************************************/
  {
    return m_scene_resources;
  }
  /**********************************************************/
  shaderio::SceneInfo& sceneInfo()
  /**********************************************************/
  {
    return m_scene_resources.sceneInfo;
  }

  /**********************************************************/
  std::vector<shaderio::Instance>& getInstances()
  /**********************************************************/
  {
    return m_scene_resources.instances;
  }
  /**********************************************************/
  std::vector<shaderio::Material>& getMaterials()
  /**********************************************************/
  {
    return m_scene_resources.materials;
  }

  // --- Data Accessors (Const) ---
  /**********************************************************/
  const Scene& data() const
  /**********************************************************/
  {
    return m_scene_resources;
  }
  /**********************************************************/
  const shaderio::SceneInfo& sceneInfo() const
  /**********************************************************/
  {
    return m_scene_resources.sceneInfo;
  }
  /**********************************************************/
  const core::Image& getEnvmap() const
  /**********************************************************/
  {
    return m_envmapImage;
  }

  /**********************************************************/
  const std::vector<shaderio::Instance>& getInstances() const
  /**********************************************************/
  {
    return m_scene_resources.instances;
  }
  /**********************************************************/
  const std::vector<shaderio::Material>& getMaterials() const
  /**********************************************************/
  {
    return m_scene_resources.materials;
  }
  /**********************************************************/
  const std::vector<shaderio::MeshPrimitive>& getMeshes() const
  /**********************************************************/
  {
    return m_scene_resources.meshes;
  }

  // --- Map Accessors (Name Lookups) ---
  /**********************************************************/
  const std::unordered_map<std::string, MaterialID>& materialMap() const
  /**********************************************************/
  {
    return m_materialMap;
  }
  /**********************************************************/
  const std::unordered_map<std::string, InstanceID>& instanceMap() const
  /**********************************************************/
  {
    return m_instanceMap;
  }
  /**********************************************************/
  const std::unordered_map<std::string, MeshID>& meshMap() const
  /**********************************************************/
  {
    return m_meshMap;
  }
  /**********************************************************/
  const std::unordered_map<std::string, TextureID>& textureMap() const
  /**********************************************************/
  {
    return m_textureMap;
  }
  /**********************************************************/
  const std::unordered_map<std::string, std::string>& meshSourcePaths() const
  /**********************************************************/
  {
    return m_meshSourcePaths;
  }
  /**********************************************************/
  const std::unordered_map<std::string, std::string>& textureSourcePaths() const
  /**********************************************************/
  {
    return m_textureSourcePaths;
  }
  /**********************************************************/
  const std::filesystem::path& envmapSourcePath() const
  /**********************************************************/
  {
    return m_envmapSourcePath;
  }
  /**********************************************************/
  const std::unordered_map<std::string, core::Image>& textureImageMap() const
  /**********************************************************/
  {
    return m_textureImageMap;
  }

  // --- Safe Resource Fetching ---
  shaderio::Material* getMaterialFromName(const std::string& name);
  MeshID getMeshIDFromName(const std::string& name) const;
  TextureID getTextureIDFromName(const std::string& name) const;
  const shaderio::MeshPrimitive& getMeshFromIdx(uint32_t index) const;

private:
  // Internal Loading Helpers
  std::vector<MeshID> loadGltf(const std::string& name,
                               const std::string& filename);
  std::vector<MeshID> loadObj(const std::string& name,
                              const std::string& filename);

  void uploadOptimizedMesh(const OptimizedPayload& payload);
  void uploadLights(LightChangedBitMask mask);
  void uploadPendingTextures(bool immediate);
  MeshID getNextFreeMeshID();

  // CPU Side Storage for Pending GPU Uploads
  struct PendingMeshTask
  {
    enum class Type
    {
      GLTF,
      PRIMITIVE
    } type;
    size_t index;
  };

  struct PendingEnvMap
  {
    std::filesystem::path filepath;
    float scale = 1.0f;
    float rotation = 0.0f;
  };

  struct PendingTexture
  {
    std::string name;
    std::string filename;
    TextureID id;
  };

  // Scene State
  Scene m_scene_resources{};
  std::shared_ptr<IDeviceAssets> m_device_resources = nullptr;
  LightManager m_lights;
  bool m_dirty = false;
  bool m_rebuild = false;
  bool m_accelerationUpdate = false;
  uint64_t m_contentRevision = 0;

  // Queues
  std::vector<OptimizedPayload> m_pendingOptimizedMesh;
  std::vector<PendingTexture> m_pendingTextures;
  std::optional<PendingEnvMap> m_pendingEnvmap;
  std::filesystem::path m_envmapSourcePath;

  // Deduplication and Naming Maps
  std::unordered_map<std::string, MaterialID> m_materialMap;
  std::unordered_map<std::string, InstanceID> m_instanceMap;
  std::unordered_map<std::string, MeshID> m_meshMap;
  std::unordered_map<std::string, TextureID> m_textureMap;
  std::unordered_map<std::string, std::string> m_meshSourcePaths;
  std::unordered_map<std::string, std::string> m_textureSourcePaths;
  std::unordered_map<std::string, core::Image> m_textureImageMap;
  std::unordered_map<std::filesystem::path, TextureID> m_fileToTextureMap;
  uint m_pendingMeshes{0};
  core::Image m_envmapImage{};
  struct GeneratedMesh
  {
    uint32_t rawBufferIndex;
    IDeviceAssets::BufferID bufferId;
  };

  // Lightmaps
  std::unordered_map<MeshID, GeneratedMesh> m_lightmapMeshes;
  std::unordered_map<MeshID, shaderio::MeshPrimitive> m_lightmapSourceMeshes;
  std::vector<TextureID> m_lightmapTextures;
};

}  // namespace scene
