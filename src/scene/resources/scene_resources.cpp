#include "scene_resources.hpp"

#include "core/math.hpp"

#define TINYOBJLOADER_IMPLEMENTATION
#include <shaders/shared/bindings.h>
#include <tiny_gltf.h>
#include <tinyobjloader/tiny_obj_loader.h>

#include <algorithm>
#include <array>
#include <exception>
#include <unordered_set>

#include <core/frustum.hpp>
#include <core/image.hpp>
#include <core/logger.hpp>
#include <core/parallel.hpp>
#include <core/path_utils.hpp>
#include <core/string_utils.hpp>
#include <core/timers.hpp>
#include <glm/gtx/string_cast.hpp>

#include "core/path_utils.hpp"
#include "light_resource_manager.hpp"
#include "models/gltf_import.hpp"
#include "models/gltf_utils.hpp"
#include "models/mesh_cache.hpp"
#include "models/obj_utils.hpp"
#include "models/optimizer.hpp"

namespace
{

/**********************************************************/
template <typename Value>
std::string getUniqueName(const std::unordered_map<std::string, Value>& nameMap,
                          const std::string& baseName)
/**********************************************************/
{
  std::string candidate = baseName;
  uint32_t counter = 1;

  // Keep checking if the name exists. If it does, increment the counter.
  while (nameMap.find(candidate) != nameMap.end())
  {
    candidate = baseName + "_" + std::to_string(counter++);
  }
  return core::trim(candidate);
}

/**********************************************************/
std::optional<std::string>
findKeyByTextureId(int targetTextureId,
                   const std::unordered_map<std::string, core::Image>& map)
/**********************************************************/
{
  for (const auto& [name, imageInfo] : map)
  {
    if (imageInfo.textureId == targetTextureId)
    {
      return name;  // Found the matching key!
    }
  }

  return std::nullopt;  // Not found
}

struct TextureSlot
{
  int* index;
  bool isData;  // Such as normals, instead of sRGB colors
};

/**********************************************************/
std::array<TextureSlot, 3> textureSlots(shaderio::Material& material)
/**********************************************************/
{
  return {{{&material.baseColorTextureIndex, false},
           {&material.normalTextureIndex, true},
           {&material.metallicRoughnessTextureIndex, true}}};
}

}  // namespace

namespace scene
{

/**********************************************************/
SceneResourcesManager::SceneResourcesManager() :
    m_lightResources(std::make_unique<LightResourceManager>())
/**********************************************************/
{
}

/**********************************************************/
SceneResourcesManager::~SceneResourcesManager() = default;

/**********************************************************/
void SceneResourcesManager::init(std::shared_ptr<IDeviceAssets> deviceResource)
/**********************************************************/
{
  m_device_resources = std::move(deviceResource);
  m_lightResources->init(m_device_resources, m_scene_resources,
                         [this](bool geometryChanged)
                         {
                           m_dirty = true;
                           m_rebuild |= geometryChanged;
                         });
}

/**********************************************************/
std::vector<MeshID>
SceneResourcesManager::loadModel(const std::string& filename, std::string name,
                                 bool addContents)
/**********************************************************/
{
  // 1. Extract Extension
  std::string ext = core::getExtension(filename);
  core::toLower(ext);

  if (name.empty())
  {
    // Loading a file again must not replace the saved path of the first one
    name = getUniqueName(m_meshSourcePaths, core::getLowercasedStem(filename));
  }

  // 3. Dispatch
  if (ext == ".gltf" || ext == ".glb")
  {
    LOGD("Loading GLTF: %s", filename.c_str());
    auto meshIds = loadGltf(name, filename, addContents);
    if (!meshIds.empty())
    {
      addMeshSource(name, filename);
    }
    return meshIds;
  }
  else if (ext == ".obj")
  {
    LOGD("Loading OBJ: %s", filename.c_str());
    auto meshIds = loadObj(name, filename);
    if (!meshIds.empty())
    {
      addMeshSource(name, filename);
    }
    return meshIds;
  }
  else
  {
    LOGE("Error: Unsupported file extension '%s' for file '%s'", ext.c_str(),
         filename.c_str());
    return {};
  }
}

/**********************************************************/
void SceneResourcesManager::addMeshSource(const std::string& name,
                                          const std::string& filename)
/**********************************************************/
{
  if (m_meshSourcePaths.insert_or_assign(name, filename).second)
  {
    m_meshSourceNames.push_back(name);
  }
}

/**********************************************************/
MeshID SceneResourcesManager::getNextFreeMeshID()
/**********************************************************/
{
  return static_cast<MeshID>(m_scene_resources.meshes.size() + m_pendingMeshes);
}

/**********************************************************/
std::vector<MeshID> SceneResourcesManager::loadGltf(const std::string& name,
                                                    const std::string& filename,
                                                    bool addContents)
/**********************************************************/
{
  std::vector<SourceStamp> sources = {stampSourceFile(filename)};
  tinygltf::Model model = scene::loadModel(filename);
  // Only the loaded model names its buffer files, so these stamps are taken
  // just after reading them
  for (const auto& file : getBufferFiles(model, filename))
    sources.push_back(stampSourceFile(file));

  const auto primitives = getTrianglePrimitives(model);
  size_t primitiveCount = 0;
  for (const auto& mesh : model.meshes)
    primitiveCount += mesh.primitives.size();
  if (primitives.size() < primitiveCount)
  {
    LOGW("Skipping %zu of %zu primitives of '%s': only triangle lists are "
         "supported.\n",
         primitiveCount - primitives.size(), primitiveCount, filename.c_str());
  }
  if (primitives.empty())
  {
    LOGW("No triangles to load in '%s'.\n", filename.c_str());
    return {};
  }

  const MeshID baseID = getNextFreeMeshID();
  std::vector<std::string> names(primitives.size());
  // The first primitive of a mesh has the name of the mesh. All of these come
  // first, so that the other primitives cannot take the name of a mesh.
  for (const bool first : {true, false})
  {
    size_t meshStart = 0;
    for (size_t i = 0; i < primitives.size(); ++i)
    {
      const size_t meshIndex = primitives[i].meshIndex;
      if (meshIndex != primitives[meshStart].meshIndex)
      {
        meshStart = i;
      }
      if ((i == meshStart) != first)
      {
        continue;
      }
      std::string meshName = model.meshes[meshIndex].name;
      if (meshName.empty())
      {
        meshName = name + "_" + std::to_string(meshIndex);
      }
      if (!first)
      {
        meshName += "_primitive" + std::to_string(i - meshStart);
      }
      names[i] = getUniqueName(m_meshMap, meshName);
      m_meshMap[names[i]] = baseID + static_cast<MeshID>(i);
    }
  }

  std::vector<MeshID> meshIDs;
  meshIDs.reserve(primitives.size());
  for (const std::string& meshName : names)
  {
    meshIDs.push_back(baseID + static_cast<MeshID>(meshIDs.size()));
    m_loadedMeshNames.push_back(meshName);
    LOGD("Registered: %s -> ID %d", meshName.c_str(), meshIDs.back());
  }

  // Generate the optimized payload
  OptimizedPayload optimized = processAndOptimizeGltf(
      core::getLowercasedStem(filename), model, core::getCacheDir(), sources);

  // Update Counters
  m_pendingMeshes += primitives.size();
  m_pendingOptimizedMesh.push_back(std::move(optimized));

  if (addContents)
  {
    addGltfContents(name, filename, model, baseID);
  }
  return meshIDs;
}

/**********************************************************/
void SceneResourcesManager::addGltfContents(const std::string& name,
                                            const std::string& filename,
                                            const tinygltf::Model& model,
                                            MeshID firstMesh)
/**********************************************************/
{
  GltfContents contents = readGltfContents(model, filename);

  const auto texture = [&](const std::string& path, bool isData)
  {
    if (path.empty())
    {
      return -1;
    }
    // addMaterial() adds it once more if it is used both ways
    const auto other = m_fileToTextureMap.find({path, !isData});
    if (other != m_fileToTextureMap.end() &&
        !m_fileToTextureMap.contains({path, isData}))
    {
      return static_cast<int>(other->second);
    }
    std::string textureName = core::getLowercasedStem(path);
    if (const auto image = EmbeddedImage::fromPath(path))
    {
      textureName = core::trim(model.images[image->index].name);
      if (textureName.empty())
      {
        textureName = name + "_image" + std::to_string(image->index);
      }
    }
    return static_cast<int>(addTexture(textureName, path, isData));
  };
  // New names, because addMaterial() and addInstance() replace equal ones
  std::vector<MaterialID> materials;
  for (GltfMaterial& material : contents.materials)
  {
    material.data.baseColorTextureIndex =
        texture(material.baseColorTexture, false);
    material.data.normalTextureIndex = texture(material.normalTexture, true);
    material.data.metallicRoughnessTextureIndex =
        texture(material.metallicRoughnessTexture, true);
    std::string materialName = core::trim(material.name);
    if (materialName.empty())
    {
      materialName = name + "_material" + std::to_string(materials.size());
    }
    materials.push_back(addMaterial(
        std::move(material.data), getUniqueName(m_materialMap, materialName)));
  }

  const auto primitives = getTrianglePrimitives(model);
  for (const GltfInstance& placed : contents.instances)
  {
    const auto sameMesh = std::ranges::equal_range(
        primitives, placed.meshIndex, {}, &GltfPrimitive::meshIndex);
    const std::string baseName = core::trim(
        placed.name.empty() ? name + "_" + std::to_string(placed.meshIndex)
                            : placed.name);
    for (const GltfPrimitive& primitive : sameMesh)
    {
      const int material = primitive.primitive->material;
      const auto index = &primitive - primitives.data();
      const auto number = &primitive - sameMesh.data();

      shaderio::Instance instance{};
      instance.translation = placed.translation;
      instance.rotation = placed.rotation;
      instance.scale = placed.scale;
      instance.meshIndex = firstMesh + static_cast<MeshID>(index);
      instance.materialIndex =
          material < 0 ? materials.back() : materials.at(material);
      instance.hit_group = MaterialType::eGltfPbr;
      const std::string instanceName =
          number == 0 ? baseName
                      : baseName + "_primitive" + std::to_string(number);
      addInstance(std::move(instance),
                  getUniqueName(m_instanceMap, instanceName));
    }
  }
}

/**********************************************************/
std::vector<MeshID> SceneResourcesManager::loadObj(const std::string& name,
                                                   const std::string& filename)
/**********************************************************/
{
  const std::vector<SourceStamp> sources = {stampSourceFile(filename)};
  auto loadedShapes = scene::loadObjPrimitives(filename);
  if (loadedShapes.meshes.empty())
  {
    return {};
  }

  auto& meshes = loadedShapes.meshes;
  auto& materials = loadedShapes.materials;

  MeshID baseID = getNextFreeMeshID();

  // 1. Process materials (unchanged)
  std::vector<MaterialID> matIdMap;
  matIdMap.reserve(materials.size());
  for (auto& material : materials)
  {
    if (!material.diffuseTexturePath.empty())
    {
      TextureID texId =
          addTexture(material.name, core::findFile(material.diffuseTexturePath,
                                                   core::getTextureDir()));
      material.pbrData.baseColorTextureIndex = texId;
    }
    MaterialID materialId =
        addMaterial(std::move(material.pbrData), material.name);
    matIdMap.emplace_back(materialId);
  }

  std::vector<MeshID> meshIDs;
  meshIDs.reserve(meshes.size());

  // 2. Register geometry and instances
  for (size_t i = 0; i < meshes.size(); i++)
  {
    // Access directly from the LoadedMesh struct
    auto& shapeName = meshes[i].name;
    auto& materialIdx = meshes[i].materialIndex;

    // Registration logic
    std::string uniqueName = getUniqueName(
        m_meshMap,
        shapeName.empty() ? name + "_" + std::to_string(i) : shapeName);
    MeshID currentID = baseID + static_cast<MeshID>(i);
    m_meshMap[uniqueName] = currentID;
    m_loadedMeshNames.push_back(uniqueName);
    meshIDs.push_back(currentID);

    // Prepare Instance
    shaderio::Instance inst;
    inst.materialIndex = (materialIdx >= 0 && materialIdx < matIdMap.size())
                             ? matIdMap[materialIdx]
                             : 0;
    inst.meshIndex = currentID;
    inst.hit_group = MaterialType::eDiffuse;
    // Not an existing name, because that would replace the other instance
    addInstance(std::move(inst), getUniqueName(m_instanceMap, uniqueName));
  }

  OptimizedPayload optimized =
      processAndOptimizeObj(name, meshes, core::getCacheDir(), sources);
  m_pendingMeshes += meshes.size();
  m_pendingOptimizedMesh.push_back(std::move(optimized));

  return meshIDs;
}

/**********************************************************/
bool SceneResourcesManager::destroyTexture(TextureID id)
/**********************************************************/
{
  // 1. Validation & Hardware destruction
  if (id == -1 || !m_device_resources->destroyTexture(id))
  {
    return false;
  }

  // 2. Clean up the Name -> ID mapping
  std::optional<std::string> old_name =
      findKeyByTextureId(id, m_textureImageMap);
  if (old_name)
  {
    m_textureImageMap.erase(old_name.value());
  }

  std::erase_if(m_fileToTextureMap,
                [id](const auto& item) { return item.second == id; });
  for (auto it = m_textureMap.begin(); it != m_textureMap.end();)
  {
    if (it->second == id)
    {
      m_textureSourcePaths.erase(it->first);
      it = m_textureMap.erase(it);
    }
    else
    {
      ++it;
    }
  }

  // 3. Update Materials
  bool modified = false;
  for (auto& material : m_scene_resources.materials)
  {
    for (const TextureSlot& slot : textureSlots(material))
    {
      if (*slot.index == static_cast<int>(id))
      {
        *slot.index = -1;
        modified = true;
      }
    }
  }

  // 4. Notify System
  if (modified)
  {
    onMaterialChange();
  }

  return true;
}

/**********************************************************/
TextureID SceneResourcesManager::addTexture(const std::string& name,
                                            const std::string& filename,
                                            bool isData)
/**********************************************************/
{
  auto fileIt = m_fileToTextureMap.find({filename, isData});
  if (fileIt != m_fileToTextureMap.end())
  {
    auto nameIt = m_textureMap.find(name);
    if (nameIt == m_textureMap.end())
    {
      m_textureMap[name] = fileIt->second;
      m_textureSourcePaths.insert_or_assign(name, filename);
    }
    else if (nameIt->second == fileIt->second)
    {
      m_textureSourcePaths.insert_or_assign(name, filename);
    }
    else if (std::ranges::none_of(m_textureMap, [&fileIt](const auto& item)
                                  { return item.second == fileIt->second; }))
    {
      // Was removed, and its name is taken now
      const std::string newName = getUniqueName(m_textureMap, name);
      m_textureMap[newName] = fileIt->second;
      m_textureSourcePaths.insert_or_assign(newName, filename);
    }
    return fileIt->second;
  }

  std::string finalName = name;
  if (m_textureMap.find(name) != m_textureMap.end())
  {
    finalName = getUniqueName(m_textureMap, name);
    LOGW("Texture name collision: '%s' already exists for a different file. "
         "Renaming... to %s\n",
         name.c_str(), finalName.c_str());
  }

  TextureID textureID = m_device_resources->reserveTextureSlot();
  m_pendingTextures.push_back({finalName, filename, textureID, isData});
  m_fileToTextureMap[{filename, isData}] = textureID;
  m_textureMap[finalName] = textureID;
  m_textureSourcePaths.insert_or_assign(finalName, filename);

  return textureID;
}

/**********************************************************/
void SceneResourcesManager::matchColorSpaces(shaderio::Material& material)
/**********************************************************/
{
  for (const auto& [index, isData] : textureSlots(material))
  {
    const auto texture =
        std::ranges::find(m_fileToTextureMap, static_cast<TextureID>(*index),
                          [](const auto& item) { return item.second; });
    if (*index <= 0 || texture == m_fileToTextureMap.end() ||
        texture->first.second == isData)
    {
      continue;
    }
    const std::string file = texture->first.first;
    const auto hasName = [this](TextureID id)
    {
      return std::ranges::any_of(m_textureMap, [id](const auto& item)
                                 { return item.second == id; });
    };
    const auto right = m_fileToTextureMap.find({file, isData});
    if (right != m_fileToTextureMap.end() && hasName(right->second))
    {
      *index = static_cast<int>(right->second);
      continue;
    }
    const auto name =
        std::ranges::find(m_textureMap, texture->second,
                          [](const auto& item) { return item.second; });
    const std::string base = name != m_textureMap.end()
                                 ? name->first
                                 : core::getLowercasedStem(file);
    *index = static_cast<int>(
        addTexture(base + (isData ? "_linear" : "_color"), file, isData));
  }
}

/**********************************************************/
void SceneResourcesManager::addEnvmap(const std::filesystem::path& filename,
                                      float scale, float rotation)
/**********************************************************/
{
  m_lightResources->queueEnvmap(filename, scale, rotation);
}

/**********************************************************/
InstanceID SceneResourcesManager::addInstance(shaderio::Instance&& instance,
                                              std::string name)
/**********************************************************/
{
  instance.transform = core::composeTransform(
      instance.translation, instance.rotation, instance.scale);
  instance.normalMatrix = core::computeNormalMatrix(instance.transform);
  name = core::trim(name);
  auto it = m_instanceMap.find(name);
  if (it != m_instanceMap.end())
  {
    InstanceID existingID = it->second;
    LOGD("[SceneResourcesManager] Replacing Instance: '%s' (ID: %d)",
         name.c_str(), existingID);
    m_scene_resources.instances[existingID] = instance;
    return existingID;
  }

  m_scene_resources.instances.push_back(instance);
  InstanceID id =
      static_cast<InstanceID>(m_scene_resources.instances.size() - 1);

  if (name.empty())
  {
    name = "Instance_" + std::to_string(id);
  }

  std::string uniqueName = getUniqueName(m_instanceMap, name);
  m_instanceMap[uniqueName] = id;
  m_instanceNames.push_back(uniqueName);
  return id;
}

/**********************************************************/
InstanceID SceneResourcesManager::createInstance(MeshID mesh)
/**********************************************************/
{
  if (m_scene_resources.materials.empty())
  {
    createMaterial({.baseColorFactor = glm::vec4(0.8f, 0.8f, 0.8f, 1.0f),
                    .ior = glm::vec3(1.5f),
                    .metallicFactor = 0.0f,
                    .roughnessFactor = 0.5f,
                    .baseColorTextureIndex = -1});
  }

  shaderio::Instance instance{};
  instance.meshIndex = mesh;
  instance.hit_group = MaterialType::eDiffuse;
  const auto& instances = m_scene_resources.instances;
  const auto other =
      std::ranges::find(instances, mesh, &shaderio::Instance::meshIndex);
  if (other != instances.end())
  {
    instance.materialIndex = other->materialIndex;
    instance.hit_group = other->hit_group;
  }

  const auto name = std::ranges::find(m_meshMap, mesh, [](const auto& item)
                                      { return item.second; });
  const InstanceID id = addInstance(
      std::move(instance),
      name != m_meshMap.end() ? getUniqueName(m_instanceMap, name->first) : "");
  onInstanceChange();
  return id;
}

/**********************************************************/
void SceneResourcesManager::clearInstances()
/**********************************************************/
{
  spliceInstances(0, m_scene_resources.instances.size(), {});
}

/**********************************************************/
void SceneResourcesManager::setInstance(InstanceID id,
                                        shaderio::Instance instance)
/**********************************************************/
{
  assert(id < m_scene_resources.instances.size());
  instance.transform = core::composeTransform(
      instance.translation, instance.rotation, instance.scale);
  instance.normalMatrix = core::computeNormalMatrix(instance.transform);
  m_scene_resources.instances[id] = instance;
  onInstanceChange();
}

/**********************************************************/
MaterialID SceneResourcesManager::createMaterial(shaderio::Material&& material)
/**********************************************************/
{
  const MaterialID id = addMaterial(std::move(material));
  onMaterialChange();
  return id;
}

/**********************************************************/
void SceneResourcesManager::setMaterial(MaterialID id,
                                        const shaderio::Material& material)
/**********************************************************/
{
  assert(id < m_scene_resources.materials.size());
  shaderio::Material& current = m_scene_resources.materials[id];
  // The acceleration structures keep cutout instances apart
  if ((current.alphaCutoff > 0.0f) != (material.alphaCutoff > 0.0f))
  {
    m_accelerationUpdate = true;
  }
  current = material;
  const size_t pending = m_pendingTextures.size();
  matchColorSpaces(current);
  if (m_pendingTextures.size() != pending)
  {
    onTextureChange();
  }
  onMaterialChange();
}

/**********************************************************/
void SceneResourcesManager::setPunctualLights(
    std::vector<shaderio::PunctualLight> lights)
/**********************************************************/
{
  assert(lights.size() <= MAX_LIGHTS);
  m_scene_resources.punctualLights = std::move(lights);
  onLightChange(LightChangedBitMask::PunctualLightChanged);
}

/**********************************************************/
void SceneResourcesManager::setPunctualLight(
    size_t index, const shaderio::PunctualLight& light)
/**********************************************************/
{
  assert(index < m_scene_resources.punctualLights.size());
  m_scene_resources.punctualLights[index] = light;
  onLightChange(LightChangedBitMask::PunctualLightChanged);
}

/**********************************************************/
void SceneResourcesManager::removePunctualLight(size_t index)
/**********************************************************/
{
  auto& lights = m_scene_resources.punctualLights;
  assert(index < lights.size());
  lights.erase(lights.begin() + index);
  onLightChange(LightChangedBitMask::PunctualLightChanged);
}

/**********************************************************/
void SceneResourcesManager::setEnvironment(const shaderio::Light& light)
/**********************************************************/
{
  shaderio::Light& stored = m_scene_resources.sceneInfo.light;
  stored.useSky = light.useSky;
  stored.useEnv = light.useEnv;
  stored.backgroundColor = light.backgroundColor;
  stored.skySimpleParam = light.skySimpleParam;
  stored.envmapLight = light.envmapLight;
  onLightChange(LightChangedBitMask::EnvmapChanged);
}

/**********************************************************/
void SceneResourcesManager::reloadLights()
/**********************************************************/
{
  onLightChange(LightChangedBitMask::All);
}

/**********************************************************/
TextureID SceneResourcesManager::loadTexture(const std::string& name,
                                             const std::string& filename)
/**********************************************************/
{
  const TextureID id = addTexture(name, filename);
  if (id != -1)
  {
    onTextureChange();
  }
  return id;
}

/**********************************************************/
void SceneResourcesManager::loadEnvmap(const std::filesystem::path& filename)
/**********************************************************/
{
  addEnvmap(filename);
  onLightChange(LightChangedBitMask::EnvmapChanged);
}

/**********************************************************/
void SceneResourcesManager::removeInstance(InstanceID id)
/**********************************************************/
{
  replaceInstances(id, 1, {});
}

/**********************************************************/
void SceneResourcesManager::removeInstances(const std::vector<InstanceID>& ids)
/**********************************************************/
{
  const std::unordered_set<InstanceID> removed(ids.begin(), ids.end());
  std::vector<InstanceEntry> kept;
  for (InstanceID i = 0; i < m_scene_resources.instances.size(); ++i)
  {
    if (!removed.contains(i))
    {
      kept.push_back(instanceEntry(i));
    }
  }
  replaceInstances(0, m_scene_resources.instances.size(), kept);
}

/**********************************************************/
void SceneResourcesManager::editInstances(
    const std::vector<InstanceID>& ids,
    const std::function<void(shaderio::Instance&)>& edit)
/**********************************************************/
{
  for (const InstanceID id : ids)
  {
    assert(id < m_scene_resources.instances.size());
    edit(m_scene_resources.instances[id]);
  }
  onInstanceChange();
}

/**********************************************************/
void SceneResourcesManager::removeMesh(MeshID id)
/**********************************************************/
{
  std::vector<InstanceID> users;
  for (InstanceID i = 0; i < m_scene_resources.instances.size(); ++i)
  {
    if (m_scene_resources.instances[i].meshIndex == id)
    {
      users.push_back(i);
    }
  }
  std::erase_if(m_meshMap,
                [id](const auto& item) { return item.second == id; });
  removeInstances(users);
}

/**********************************************************/
void SceneResourcesManager::removeTexture(TextureID id)
/**********************************************************/
{
  for (auto& material : m_scene_resources.materials)
  {
    for (const TextureSlot& slot : textureSlots(material))
    {
      if (*slot.index == static_cast<int>(id))
      {
        *slot.index = -1;
      }
    }
  }
  std::erase_if(m_textureMap,
                [id](const auto& item) { return item.second == id; });
  onMaterialChange();
}

/**********************************************************/
size_t SceneResourcesManager::countInstances(MeshID id) const
/**********************************************************/
{
  return static_cast<size_t>(std::ranges::count(
      m_scene_resources.instances, id, &shaderio::Instance::meshIndex));
}

/**********************************************************/
size_t SceneResourcesManager::countMaterials(TextureID id) const
/**********************************************************/
{
  return static_cast<size_t>(std::ranges::count_if(
      m_scene_resources.materials,
      [id](shaderio::Material material)
      {
        return std::ranges::any_of(
            textureSlots(material), [id](const TextureSlot& slot)
            { return *slot.index == static_cast<int>(id); });
      }));
}

/**********************************************************/
void SceneResourcesManager::setMeshNames(
    std::unordered_map<std::string, MeshID> names)
/**********************************************************/
{
  m_meshMap = std::move(names);
  ++m_contentRevision;
}

/**********************************************************/
void SceneResourcesManager::setTextureNames(
    std::unordered_map<std::string, TextureID> names)
/**********************************************************/
{
  m_textureMap = std::move(names);
  ++m_contentRevision;
}

/**********************************************************/
std::vector<std::string> SceneResourcesManager::removedMeshNames() const
/**********************************************************/
{
  std::vector<bool> named(m_loadedMeshNames.size(), false);
  for (const auto& [name, id] : m_meshMap)
  {
    named[id] = true;
  }
  std::vector<std::string> removed;
  for (size_t i = 0; i < named.size(); ++i)
  {
    if (!named[i])
    {
      removed.push_back(m_loadedMeshNames[i]);
    }
  }
  return removed;
}

/**********************************************************/
InstanceEntry SceneResourcesManager::instanceEntry(InstanceID id) const
/**********************************************************/
{
  return {.instance = m_scene_resources.instances[id],
          .name = m_instanceNames[id],
          .lightmapRevision = m_lightmapRevision};
}

/**********************************************************/
void SceneResourcesManager::replaceInstances(
    size_t first, size_t count, const std::vector<InstanceEntry>& entries)
/**********************************************************/
{
  spliceInstances(first, count, entries);
  onInstanceChange();
}

/**********************************************************/
void SceneResourcesManager::spliceInstances(
    size_t first, size_t count, const std::vector<InstanceEntry>& entries)
/**********************************************************/
{
  auto& instances = m_scene_resources.instances;
  assert(first + count <= instances.size());
  for (size_t i = first; i < first + count; ++i)
  {
    m_instanceMap.erase(m_instanceNames[i]);
  }
  instances.erase(instances.begin() + first, instances.begin() + first + count);
  m_instanceNames.erase(m_instanceNames.begin() + first,
                        m_instanceNames.begin() + first + count);

  std::vector<shaderio::Instance> added;
  std::vector<std::string> names;
  added.reserve(entries.size());
  names.reserve(entries.size());
  for (const InstanceEntry& entry : entries)
  {
    added.push_back(entry.instance);
    if (entry.lightmapRevision != m_lightmapRevision)
    {
      added.back().lightmapTextureIndex = 0;  // Freed by a later bake
    }
    names.push_back(getUniqueName(m_instanceMap, entry.name));
    m_instanceMap[names.back()] = 0;  // Reserves the name
  }
  instances.insert(instances.begin() + first, added.begin(), added.end());
  m_instanceNames.insert(m_instanceNames.begin() + first, names.begin(),
                         names.end());
  for (size_t i = first; i < m_instanceNames.size(); ++i)
  {
    m_instanceMap[m_instanceNames[i]] = static_cast<InstanceID>(i);
  }
}

/**********************************************************/
MaterialID SceneResourcesManager::addMaterial(shaderio::Material&& material,
                                              std::string name)
/**********************************************************/
{
  matchColorSpaces(material);
  name = core::trim(name);
  auto it = m_materialMap.find(name);
  if (it != m_materialMap.end())
  {
    MaterialID existingID = it->second;
    LOGD("[SceneResourcesManager] Overwriting existing material: '%s' (ID: %d)",
         name.c_str(), existingID);
    m_scene_resources.materials[existingID] = material;
    return existingID;
  }

  m_scene_resources.materials.push_back(std::move(material));
  MaterialID id =
      static_cast<MaterialID>(m_scene_resources.materials.size() - 1);
  if (name.empty())
  {
    name = "Material_" + std::to_string(id);
  }

  std::string uniqueName = getUniqueName(m_materialMap, name);
  m_materialMap[uniqueName] = id;
  return id;
}

/**********************************************************/
void SceneResourcesManager::uploadOptimizedMesh(OptimizedPayload&& payload)
/**********************************************************/
{
  if (payload.rawBuffer.empty() || payload.primitives.empty())
  {
    LOGW("Warning: Attempting to upload an empty optimized mesh.");
    return;
  }

  // 1. Upload the single unified binary blob
  const auto& data =
      m_scene_resources.meshData.emplace_back(std::move(payload.rawBuffer));

  const auto bufferHandle = m_device_resources->upload(data);
  const size_t startSize = m_scene_resources.meshes.size();
  m_scene_resources.meshes.reserve(startSize + payload.primitives.size());

  for (auto mesh : payload.primitives)
  {
    mesh.rawBufferIndex = m_scene_resources.meshData.size() - 1;
    mesh.buffer = {.address = bufferHandle.address};
    m_device_resources->linkMeshToBuffer(m_scene_resources.meshes.size(),
                                         bufferHandle.id);
    m_scene_resources.meshes.emplace_back(mesh);
  }
  m_pendingMeshes -= payload.primitives.size();
}

/**********************************************************/
void SceneResourcesManager::uploadPendingTextures(bool immediate)
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  std::map<std::string, tinygltf::Model> models;
  for (const PendingTexture& texture : m_pendingTextures)
  {
    const auto embedded = EmbeddedImage::fromPath(texture.filename);
    if (embedded && !models.contains(embedded->modelFile))
    {
      models[embedded->modelFile] = scene::loadModel(embedded->modelFile);
    }
  }

  std::vector<core::Image> images(m_pendingTextures.size());
  core::parallelFor(
      images.size(),
      [&](size_t i)
      {
        const std::string& filename = m_pendingTextures[i].filename;
        const auto embedded = EmbeddedImage::fromPath(filename);
        if (!embedded)
        {
          images[i] = core::loadRawImage(filename);
          return;
        }
        const auto& encoded = models.at(embedded->modelFile).images;
        if (embedded->index < encoded.size())
        {
          images[i] = core::decodeRawImage(encoded[embedded->index].image);
          images[i].filename = filename;
        }
      });

  for (size_t i = 0; i < images.size(); ++i)
  {
    auto& [name, filename, id, isData] = m_pendingTextures[i];
    core::Image& raw = images[i];
    if (!raw.isValid())
    {
      LOGW("Texture '%s' has no image, so no material uses it.\n",
           name.c_str());
      for (auto& material : m_scene_resources.materials)
      {
        for (const TextureSlot& slot : textureSlots(material))
        {
          if (*slot.index == static_cast<int>(id))
          {
            *slot.index = -1;
          }
        }
      }
      continue;
    }
    raw.mipmaps = true;
    raw.isData = isData;
    if (!m_device_resources->addAndUploadTexture(raw, id, immediate))
    {
      throw std::runtime_error(
          fmt::format("[SceneResourcesManager] Failed to add and upload "
                      "texture '{}'. (Filename: {})",
                      name, filename));
    }

    raw.textureId = id;
    m_textureImageMap.insert_or_assign(name, std::move(raw));
  }
  m_pendingTextures.clear();
}

/**********************************************************/
void SceneResourcesManager::finalizeSceneResources()
/**********************************************************/
{
  ++m_contentRevision;
  ++m_meshRevision;
  // Start the upload
  m_device_resources->beginUploading();

  // Upload meshes
  for (auto& mesh : m_pendingOptimizedMesh)
  {
    uploadOptimizedMesh(std::move(mesh));
  }
  m_pendingOptimizedMesh.clear();
  assert(m_pendingOptimizedMesh.size() == 0 && m_pendingMeshes == 0);

  // Upload textures
  uploadPendingTextures(false);

  // Extract light
  m_lightResources->uploadLights(LightChangedBitMask::All);

  m_device_resources->uploadSceneResoures(m_scene_resources.meshes,
                                          m_scene_resources.instances,
                                          m_scene_resources.materials);
  m_device_resources->endUploading();
  m_rebuild = true;
}

/**********************************************************/
void SceneResourcesManager::clear()
/**********************************************************/
{
  ++m_contentRevision;
  ++m_meshRevision;
  // Reset the core data structures
  m_scene_resources = Scene{};  // This handles instances, materials, etc.

  // Clear all naming and deduplication maps
  m_materialMap.clear();
  m_meshMap.clear();
  m_textureMap.clear();
  m_meshSourcePaths.clear();
  m_meshSourceNames.clear();
  m_textureSourcePaths.clear();
  m_instanceMap.clear();
  m_instanceNames.clear();
  m_loadedMeshNames.clear();
  m_fileToTextureMap.clear();
  m_textureImageMap.clear();
  m_lightResources->clear();

  // Reset pending task counters and queues
  m_pendingMeshes = 0;
  m_pendingOptimizedMesh.clear();
  m_pendingTextures.clear();
}

/**********************************************************/
void SceneResourcesManager::update(const CameraPtr& camera)
/**********************************************************/
{
  updateSceneInfo(camera);
  m_rebuild = false;
  m_dirty = false;
  m_accelerationUpdate = false;
}

/**********************************************************/
void SceneResourcesManager::updateSceneInfo(const CameraPtr& camera)
/**********************************************************/
{
  const glm::mat4& viewMatrix = camera->getViewMatrix();
  const glm::mat4& projMatrix = camera->getPerspectiveMatrix();

  m_scene_resources.sceneInfo.viewMatrix = viewMatrix;
  m_scene_resources.sceneInfo.projMatrix = projMatrix;
  m_scene_resources.sceneInfo.viewProjMatrix = projMatrix * viewMatrix;
  m_scene_resources.sceneInfo.projInvMatrix = glm::inverse(projMatrix);
  m_scene_resources.sceneInfo.viewInvMatrix = glm::inverse(viewMatrix);
  m_scene_resources.sceneInfo.cameraPosition = camera->getEye();
  m_scene_resources.sceneInfo.nearZ = camera->getClipPlanes().x;

  auto cameraFrustum =
      core::extractFrustumPlanes(m_scene_resources.sceneInfo.viewProjMatrix);
  for (int i = 0; i < 6; ++i)
  {
    m_scene_resources.sceneInfo.frustumPlanes[i] = cameraFrustum.planes[i];
  }
}

/**********************************************************/
void SceneResourcesManager::onTextureChange()
/**********************************************************/
{
  ++m_contentRevision;
  m_device_resources->beginUploading();
  uploadPendingTextures(true);
  m_device_resources->endUploading();
  m_dirty = true;
}

/**********************************************************/
void SceneResourcesManager::onLightChange(LightChangedBitMask mask)
/**********************************************************/
{
  ++m_contentRevision;
  // Punctual and area lights are uploaded with the next frame, like the
  // instances. Only the environment map waits for the GPU.
  const bool needsUpload = (mask & LightChangedBitMask::EnvmapChanged) != 0;
  if (needsUpload)
  {
    m_device_resources->beginUploading();
  }
  m_lightResources->uploadLights(mask);
  if (needsUpload)
  {
    m_device_resources->endUploading();
  }
  m_dirty = true;
}

/**********************************************************/
void SceneResourcesManager::onMaterialChange()
/**********************************************************/
{
  ++m_contentRevision;
  // Uploaded with the next frame, like the instances
  m_device_resources->queueMaterials(m_scene_resources.materials);
  m_lightResources->uploadLights(LightChangedBitMask::AreaLightChanged);
  m_dirty = true;
}

/**********************************************************/
void SceneResourcesManager::onInstanceChange()
/**********************************************************/
{
  ++m_contentRevision;
  // Uploaded with the next frame, because this runs for every frame of a drag
  m_device_resources->queueInstances(m_scene_resources.instances);
  m_lightResources->uploadLights(LightChangedBitMask::AreaLightChanged);
  m_accelerationUpdate = true;
  setDirty(true);
}

/**********************************************************/
void SceneResourcesManager::installLightmapMeshes(
    std::vector<LightmapMeshUpload> meshes)
/**********************************************************/
{
  m_lightResources->installLightmapMeshes(std::move(meshes));
  ++m_meshRevision;
}

/**********************************************************/
void SceneResourcesManager::installLightmapTextures(
    std::vector<LightmapTextureUpload> textures)
/**********************************************************/
{
  m_lightResources->installLightmapTextures(std::move(textures));
  ++m_lightmapRevision;
}

/**********************************************************/
const shaderio::MeshPrimitive&
SceneResourcesManager::lightmapSourceMesh(MeshID index) const
/**********************************************************/
{
  return m_lightResources->lightmapSourceMesh(index);
}

/**********************************************************/
const core::Image& SceneResourcesManager::getEnvmap() const
/**********************************************************/
{
  return m_lightResources->envmapImage();
}

/**********************************************************/
const std::filesystem::path& SceneResourcesManager::envmapSourcePath() const
/**********************************************************/
{
  return m_lightResources->envmapSourcePath();
}

/**********************************************************/
void SceneResourcesManager::setSceneInfo(
    shaderio::SceneInfo sceneInfo,
    std::vector<shaderio::PunctualLight> punctualLights)
/**********************************************************/
{
  m_lightResources->prepareSceneInfo(sceneInfo);
  m_scene_resources.sceneInfo = sceneInfo;
  m_scene_resources.punctualLights = std::move(punctualLights);
}

/**********************************************************/
const shaderio::Material*
SceneResourcesManager::getMaterialFromName(const std::string& name) const
/**********************************************************/
{
  auto it = m_materialMap.find(name);
  return (it != m_materialMap.end()) ? &m_scene_resources.materials[it->second]
                                     : nullptr;
}

/**********************************************************/
const shaderio::MeshPrimitive&
SceneResourcesManager::getMeshFromIdx(uint32_t index) const
/**********************************************************/
{
  assert(index < m_scene_resources.meshes.size());
  return m_scene_resources.meshes[index];
}

/**********************************************************/
MeshID SceneResourcesManager::getMeshIDFromName(const std::string& name) const
/**********************************************************/
{
  auto it = m_meshMap.find(name);
  if (it != m_meshMap.end())
    return it->second;

  throw std::runtime_error(
      fmt::format("[SceneResourcesManager] Mesh name '{}' not found.", name));
}

/**********************************************************/
TextureID
SceneResourcesManager::getTextureIDFromName(const std::string& name) const
/**********************************************************/
{
  auto it = m_textureMap.find(name);
  if (it != m_textureMap.end())
    return it->second;

  throw std::runtime_error(fmt::format(
      "[SceneResourcesManager] Texture name '{}' not found.", name));
}

}  // namespace scene
