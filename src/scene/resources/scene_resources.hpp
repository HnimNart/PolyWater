#pragma once

#include <fmt/format.h>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

#include "backend/interfaces/device_assets_interface.hpp"
#include "core/camera.hpp"
#include "light_resource_manager.hpp"
#include "models/optimizer.hpp"
#include "scene.hpp"
#include "scene_resource_types.hpp"

namespace tinygltf
{
class Model;
}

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
  // Scene files list the materials, textures and instances of glTF models
  // themselves. For a model that the user opens, set addContents to add them.
  std::vector<MeshID> loadModel(const std::string& filename,
                                std::string name = "",
                                bool addContents = false);
  // An image inside a model has the path of scene::EmbeddedImage as its file.
  // Linear textures hold data, such as normals, instead of sRGB colors
  TextureID addTexture(const std::string& name, const std::string& filename,
                       bool isData = false);
  [[nodiscard]] bool destroyTexture(TextureID id);
  void addEnvmap(const std::filesystem::path& filename, float scale = 1.0f,
                 float rotation = 0.0f);

  // Process queued CPU assets and move to GPU
  void finalizeSceneResources();

  // --- Scene Composition ---
  // For loading. Nothing is uploaded before finalizeSceneResources().
  InstanceID addInstance(shaderio::Instance&& instance, std::string name = "");
  MaterialID addMaterial(shaderio::Material&& material, std::string name = "");
  void clearInstances();
  void setSceneInfo(shaderio::SceneInfo sceneInfo,
                    std::vector<shaderio::PunctualLight> punctualLights);

  // --- Editing ---
  // These count as a change and queue the upload that they need. To edit a
  // value, change a copy of it and pass that to the setter.
  void setInstance(InstanceID id, shaderio::Instance instance);  // Also updates
                                                                 // the matrices
  MaterialID createMaterial(shaderio::Material&& material);
  void setMaterial(MaterialID id, const shaderio::Material& material);
  void setPunctualLights(std::vector<shaderio::PunctualLight> lights);
  void setPunctualLight(size_t index, const shaderio::PunctualLight& light);
  void removePunctualLight(size_t index);  // Moves the indices behind it
  // Takes the sky, environment map and background color, but not the punctual
  // and area lights
  void setEnvironment(const shaderio::Light& light);
  void reloadLights();
  // Like addTexture() and addEnvmap(), but for a scene that is already loaded
  TextureID loadTexture(const std::string& name, const std::string& filename);
  void loadEnvmap(const std::filesystem::path& filename);
  // Uses the material and shader type that the mesh already has elsewhere.
  InstanceID createInstance(MeshID mesh);
  void removeInstance(InstanceID id);  // Moves the indices behind it
  void removeInstances(const std::vector<InstanceID>& ids);
  // Edits several at once. Not for the transform, which needs setInstance().
  void editInstances(const std::vector<InstanceID>& ids,
                     const std::function<void(shaderio::Instance&)>& edit);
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

  void replaceInstances(size_t first, size_t count,
                        const std::vector<InstanceEntry>& entries);
  [[nodiscard]] InstanceEntry instanceEntry(InstanceID id) const;

  // --- Runtime Updates ---
  void update(const CameraPtr& camera);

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

  // --- Data Accessors ---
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
  // The names of meshSourcePaths(), in the order that the files were loaded.
  // Mesh IDs and the names of equally named meshes depend on it.
  /**********************************************************/
  const std::vector<std::string>& meshSourceNames() const
  /**********************************************************/
  {
    return m_meshSourceNames;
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
  const shaderio::Material* getMaterialFromName(const std::string& name) const;
  MeshID getMeshIDFromName(const std::string& name) const;
  TextureID getTextureIDFromName(const std::string& name) const;
  const shaderio::MeshPrimitive& getMeshFromIdx(uint32_t index) const;

private:
  // The tests build scenes without files. Defined there.
  friend struct SceneResourcesTestAccess;

  // Call after a change to upload it
  void onMaterialChange();
  void onLightChange(LightChangedBitMask mask);
  void onTextureChange();
  void onInstanceChange();
  void spliceInstances(size_t first, size_t count,
                       const std::vector<InstanceEntry>& entries);

  // Internal Loading Helpers
  std::vector<MeshID> loadGltf(const std::string& name,
                               const std::string& filename, bool addContents);
  void addGltfContents(const std::string& name, const std::string& filename,
                       const tinygltf::Model& model, MeshID firstMesh);
  std::vector<MeshID> loadObj(const std::string& name,
                              const std::string& filename);

  // Colors need sRGB textures and the other maps linear ones. Where a material
  // has the wrong kind, this adds the file once more as the right one.
  void matchColorSpaces(shaderio::Material& material);
  void addMeshSource(const std::string& name, const std::string& filename);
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
    bool isData;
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
  std::vector<std::string> m_meshSourceNames;  // In loading order
  std::unordered_map<std::string, std::string> m_textureSourcePaths;
  std::unordered_map<std::string, core::Image> m_textureImageMap;
  std::map<std::pair<std::string, bool>, TextureID>
      m_fileToTextureMap;  // By file and whether it is data
  uint m_pendingMeshes{0};
};

}  // namespace scene
