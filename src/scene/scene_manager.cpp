#include "scene_manager.hpp"

#include <algorithm>
#include <set>

#include <core/file_operations.hpp>

#include "core/logger.hpp"
#include "core/math.hpp"
#include "core/string_utils.hpp"
#include "core/timers.hpp"
#include "models/gltf_import.hpp"
#include "scene_definition.hpp"

namespace
{

/**********************************************************/
bool isGltf(const std::string& filename)
/**********************************************************/
{
  std::string extension = core::getExtension(filename);
  core::toLower(extension);
  return extension == ".gltf" || extension == ".glb";
}

// Adds the names of the IDs from firstNew on
/**********************************************************/
template <typename NameMap>
void addNewNames(const NameMap& nameMap, size_t firstNew,
                 std::set<std::string>& names)
/**********************************************************/
{
  for (const auto& [name, id] : nameMap)
  {
    if (id >= firstNew)
    {
      names.insert(name);
    }
  }
}

}  // namespace

namespace scene
{

/**********************************************************/
SceneManager::SceneManager(std::shared_ptr<IDeviceAssets> deviceResources)
/**********************************************************/
{
  init(std::move(deviceResources));
}

/**********************************************************/
void SceneManager::init(std::shared_ptr<IDeviceAssets> deviceResources)
/**********************************************************/
{
  m_scene_resources.init(std::move(deviceResources));
}

/**********************************************************/
void SceneManager::clear()
/**********************************************************/
{
  m_scene_resources.clear();
}

/**********************************************************/
void SceneManager::onPreRender()
/**********************************************************/
{
  m_scene_resources.update(m_camera);
}

/**********************************************************/
const Scene* SceneManager::getScenePtr() const
/**********************************************************/
{
  return &gltfResources();
}

// --------------------------------------------------
// Scene / Resources
// --------------------------------------------------

/**********************************************************/
void SceneManager::buildSceneFromDefinition(
    const SceneDefinition& data,
    const std::vector<std::filesystem::path>& searchDirs)
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  // Load Meshes & Keep ID Mapping
  std::vector<MeshID> meshIdMap;
  std::set<std::string> importedMaterials;
  std::set<std::string> importedInstances;
  for (const auto& val : data.meshPaths)
  {
    std::string fullPath = core::findFile(val.path, searchDirs);
    const bool importGltf = val.importGltf && isGltf(fullPath);
    if (val.importGltf && !importGltf)
    {
      LOGW("importGltf is ignored for '%s', which is not a glTF file.\n",
           val.path.c_str());
    }
    const size_t materialCount = m_scene_resources.getMaterials().size();
    const size_t instanceCount = m_scene_resources.getInstances().size();
    std::vector<MeshID> newMeshIds =
        m_scene_resources.loadModel(fullPath, val.name, importGltf);
    if (importGltf)
    {
      addNewNames(m_scene_resources.materialMap(), materialCount,
                  importedMaterials);
      addNewNames(m_scene_resources.instanceMap(), instanceCount,
                  importedInstances);
    }
    meshIdMap.insert(meshIdMap.end(), newMeshIds.begin(), newMeshIds.end());
  }

  if (data.instancesComplete && importedInstances.empty())
  {
    m_scene_resources.clearInstances();
  }
  else if (data.instancesComplete)
  {
    // Those of OBJ files
    const auto names = m_scene_resources.instanceMap();
    for (const auto& [name, id] : names)
    {
      if (!importedInstances.contains(name))
      {
        m_scene_resources.removeInstance(
            m_scene_resources.instanceMap().at(name));
      }
    }
  }
  auto meshNames = m_scene_resources.meshMap();
  for (const std::string& name : data.removedMeshes)
  {
    meshNames.erase(name);
  }
  m_scene_resources.setMeshNames(std::move(meshNames));

  // Load Textures & Keep ID Mapping
  // An imported texture can have the name of one in the scene file
  std::unordered_map<std::string, TextureID> sceneTextures;
  for (const auto& val : data.texturePaths)
  {
    std::string fullPath;
    if (auto embedded = EmbeddedImage::fromPath(val.path))
    {
      embedded->modelFile = core::findFile(embedded->modelFile, searchDirs);
      fullPath = embedded->path();
    }
    else
    {
      fullPath = core::findFile(val.path, searchDirs);
    }
    const auto isData = [&val](const DataMaterial& material)
    {
      return material.normalTextureId == val.name ||
             material.metallicRoughnessTextureId == val.name;
    };
    const TextureID id = m_scene_resources.addTexture(
        val.name, fullPath, std::ranges::any_of(data.materials, isData));
    if (!importedMaterials.empty())
    {
      sceneTextures[val.name] = id;
    }
  }
  const auto findTexture = [&](const std::string& name)
  {
    const auto it = sceneTextures.find(name);
    return static_cast<int>(it != sceneTextures.end()
                                ? it->second
                                : m_scene_resources.getTextureIDFromName(name));
  };

  // Create Materials & Keep ID Mapping
  for (const auto& matData : data.materials)
  {
    const bool imported = importedMaterials.contains(matData.name);
    const auto given = [&](const char* key)
    { return !imported || matData.givenKeys.contains(key); };
    const auto textureIndex = [&](const std::string& name, int none)
    {
      if (!name.empty() && !sceneTextures.contains(name) &&
          !m_scene_resources.textureMap().contains(name))
      {
        LOGW("Material '%s' gets no texture: there is no texture '%s'.\n",
             matData.name.c_str(), name.c_str());
        return none;
      }
      return name.empty() ? none : findTexture(name);
    };
    const shaderio::Material defaults{};
    shaderio::Material info =
        imported ? *m_scene_resources.getMaterialFromName(matData.name)
                 : defaults;
    if (given("baseColor"))
      info.baseColorFactor = matData.baseColor;
    if (given("metallic"))
      info.metallicFactor = fmaxf(1e-4f, matData.metallic);
    if (given("roughness"))
      info.roughnessFactor = fmaxf(1e-3f, matData.roughness);
    if (given("emission"))
      info.emission = matData.emission;
    if (given("ior"))
      info.ior = matData.ior;
    if (given("extinction"))
      info.sigma_t = matData.extinction;
    if (given("asymmetry"))
      info.asymmetry = matData.asymmetry;
    if (given("checker"))
    {
      info.checkerColor = matData.checkerColor;
      info.checkerScale = matData.checkerScale;
    }
    if (given("alphaCutoff"))
      info.alphaCutoff = matData.alphaCutoff;
    if (given("normalScale"))
      info.normalScale = matData.normalScale;

    // Resolve Texture Index
    if (given("textureId"))
      info.baseColorTextureIndex =
          textureIndex(matData.textureId, defaults.baseColorTextureIndex);
    if (given("normalTextureId"))
      info.normalTextureIndex =
          textureIndex(matData.normalTextureId, defaults.normalTextureIndex);
    if (given("metallicRoughnessTextureId"))
      info.metallicRoughnessTextureIndex =
          textureIndex(matData.metallicRoughnessTextureId,
                       defaults.metallicRoughnessTextureIndex);
    m_scene_resources.addMaterial(std::move(info), matData.name);
  }

  // Create Instances
  for (const auto& instData : data.instances)
  {
    const bool imported = importedInstances.contains(instData.name);
    const auto given = [&](const char* key)
    { return !imported || instData.givenKeys.contains(key); };
    shaderio::Instance inst{};
    if (imported)
    {
      const InstanceID id = m_scene_resources.instanceMap().at(instData.name);
      inst = m_scene_resources.getInstances()[id];
    }
    if (given("translate"))
      inst.translation = instData.translation;
    if (given("scale"))
      inst.scale = instData.scale;
    if (given("rotate"))
      inst.rotation = core::eulerToQuat(instData.rotation);
    if (given("hitGroup"))
      inst.hit_group = instData.hitGroup;

    // Resolve Mesh ID
    if (given("meshId"))
      inst.meshIndex =
          m_scene_resources.meshMap().contains(instData.meshId)
              ? m_scene_resources.getMeshIDFromName(instData.meshId)
              : -1;
    if (inst.meshIndex == -1)
    {
      LOGW("Skipping instance '%s': there is no mesh '%s'.\n",
           instData.name.c_str(), instData.meshId.c_str());
      continue;
    }

    // Resolve Material ID
    if (given("materialId") &&
        !m_scene_resources.materialMap().contains(instData.materialId))
    {
      LOGW("Skipping instance '%s': there is no material '%s'.\n",
           instData.name.c_str(), instData.materialId.c_str());
      continue;
    }
    if (given("materialId"))
      inst.materialIndex =
          m_scene_resources.materialMap().at(instData.materialId);

    m_scene_resources.addInstance(std::move(inst), instData.name);
  }

  // Fill SceneInfo (Lights & Globals)
  shaderio::SceneInfo sceneInfo = m_scene_resources.sceneInfo();
  sceneInfo.light.useSky = data.useSky;
  sceneInfo.light.skySimpleParam = data.sky;
  sceneInfo.light.backgroundColor = data.backgroundColor;

  std::vector<shaderio::PunctualLight> lights;
  for (const auto& l : data.lights)
  {
    if (lights.size() >= MAX_LIGHTS)
    {
      break;
    }

    auto& light = lights.emplace_back();
    light.position = l.position;
    light.color = l.color;
    light.intensity = l.intensity;
    light.type = l.type;
    light.direction = l.direction;
    light.coneAngle = l.coneAngle;
  }
  if (lights.empty())
  {
    lights.emplace_back();
  }

  if (data.envmap.useEnvMap)
  {
    m_scene_resources.addEnvmap(
        core::findFile(data.envmap.path, searchDirs).string(),
        data.envmap.scale, data.envmap.rotation);
    sceneInfo.light.useEnv = true;
    sceneInfo.light.useSky = false;
  }
  m_scene_resources.setSceneInfo(sceneInfo, std::move(lights));

  // Setup Camera
  m_camera->setLookat(data.camera.eye, data.camera.center, data.camera.up);
  m_camera->setClipPlanes(data.camera.clip);
  m_camera->setClean();
}

/**********************************************************/
const Scene& SceneManager::gltfResources() const
/**********************************************************/
{
  return m_scene_resources.data();
}

/**********************************************************/
SceneResourcesManager& SceneManager::sceneResourceManager()
/**********************************************************/
{
  return m_scene_resources;
}

/**********************************************************/
const SceneResourcesManager& SceneManager::sceneResourceManager() const
/**********************************************************/
{
  return m_scene_resources;
}

/**********************************************************/
const shaderio::SceneInfo& SceneManager::sceneInfo() const
/**********************************************************/
{
  return m_scene_resources.sceneInfo();
}

// --------------------------------------------------
// Camera
// --------------------------------------------------

/**********************************************************/
void SceneManager::setCamera(CameraPtr camera)
/**********************************************************/
{
  m_camera = std::move(camera);
}

/**********************************************************/
CameraPtr SceneManager::camera() const
/**********************************************************/
{
  return m_camera;
}

}  // namespace scene
