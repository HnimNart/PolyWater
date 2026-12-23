#pragma once

#include <fmt/format.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>

#include "core/camera.hpp"
#include "light_resource_manager.hpp"
#include "models/optimizer.hpp"
#include "renderer/interfaces/device_assets_interface.hpp"
#include "scene.hpp"
#include "scene_resource_types.hpp"

namespace scene
{

class LightResourceManager;

class SceneResourcesManager
{
public:
  // --- Lifecycle ---
  SceneResourcesManager();
  ~SceneResourcesManager();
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
  // Call onInstanceChange() or onMaterialChange() afterwards to upload them.
  // finalizeSceneResources() does it too, and is needed for new meshes.
  InstanceID addInstance(shaderio::Instance&& instance, std::string name = "");
  MaterialID addMaterial(shaderio::Material&& material, std::string name = "");
  void setSceneInfo(shaderio::SceneInfo sceneInfo);

  // --- Editing ---
  // These already call the on...Change() that they need.
  // Uses the material and shader type that the mesh already has elsewhere.
  InstanceID createInstance(MeshID mesh);
  void removeInstance(InstanceID id);  // Moves the indices behind it
  // Also removes the instances of the mesh
  void removeMesh(MeshID id);
  // Also takes it out of the materials that use it
  void removeTexture(TextureID id);
  [[nodiscard]] size_t countInstances(MeshID id) const;
  [[nodiscard]] size_t countMaterials(TextureID id) const;

  // Meshes and textures only lose their name when they are removed. The data
  // stays loaded until clear(), so that other indices stay valid, nothing in
  // use is freed, and an undo needs no upload.
  void setMeshNames(std::unordered_map<std::string, MeshID> names);
  void setTextureNames(std::unordered_map<std::string, TextureID> names);
  [[nodiscard]] std::vector<std::string> removedMeshNames() const;

  // Call onInstanceChange() afterwards
  void replaceInstances(size_t first, size_t count,
                        const std::vector<InstanceEntry>& entries);
  [[nodiscard]] InstanceEntry instanceEntry(InstanceID id) const;

  // --- Runtime Updates ---
  void update(const CameraPtr& camera);

  void onMaterialChange();
  void onLightChange(LightChangedBitMask mask);
  void onTextureChange();
  void onInstanceChange();
  void installLightmapMeshes(std::vector<LightmapMeshUpload> meshes);
  void installLightmapTextures(std::vector<LightmapTextureUpload> textures);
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
  // Changes with the meshes or their data. Unlike contentRevision(), it also
  // changes for generated lightmap meshes, which do not make a bake outdated.
  /**********************************************************/
  [[nodiscard]] uint64_t meshRevision() const noexcept
  /**********************************************************/
  {
    return m_meshRevision;
  }

  // Changes with every bake or cached bake that is installed
  /**********************************************************/
  [[nodiscard]] uint64_t lightmapRevision() const noexcept
  /**********************************************************/
  {
    return m_lightmapRevision;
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
  // Call onLightChange() after a change to upload it
  /**********************************************************/
  std::vector<shaderio::PunctualLight>& getPunctualLights()
  /**********************************************************/
  {
    return m_scene_resources.punctualLights;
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
  const core::Image& getEnvmap() const;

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
  const std::vector<shaderio::PunctualLight>& getPunctualLights() const
  /**********************************************************/
  {
    return m_scene_resources.punctualLights;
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
  const std::filesystem::path& envmapSourcePath() const;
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

  void uploadOptimizedMesh(OptimizedPayload&& payload);
  void uploadPendingTextures(bool immediate);
  void updateSceneInfo(const CameraPtr& camera);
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

  struct PendingTexture
  {
    std::string name;
    std::string filename;
    TextureID id;
  };

  // Scene State
  Scene m_scene_resources{};
  std::shared_ptr<IDeviceAssets> m_device_resources = nullptr;
  std::unique_ptr<LightResourceManager> m_lightResources;
  bool m_dirty = false;
  bool m_rebuild = false;
  bool m_accelerationUpdate = false;
  uint64_t m_contentRevision = 0;
  uint64_t m_meshRevision = 0;
  uint64_t m_lightmapRevision = 0;

  // Queues
  std::vector<OptimizedPayload> m_pendingOptimizedMesh;
  std::vector<PendingTexture> m_pendingTextures;

  // Deduplication and Naming Maps
  std::unordered_map<std::string, MaterialID> m_materialMap;
  std::unordered_map<std::string, InstanceID> m_instanceMap;
  std::vector<std::string> m_instanceNames;  // By index, same as the map
  std::unordered_map<std::string, MeshID> m_meshMap;
  std::vector<std::string> m_loadedMeshNames;  // By index, also if removed
  std::unordered_map<std::string, TextureID> m_textureMap;
  std::unordered_map<std::string, std::string> m_meshSourcePaths;
  std::unordered_map<std::string, std::string> m_textureSourcePaths;
  std::unordered_map<std::string, core::Image> m_textureImageMap;
  std::unordered_map<std::filesystem::path, TextureID> m_fileToTextureMap;
  uint m_pendingMeshes{0};
};

}  // namespace scene
