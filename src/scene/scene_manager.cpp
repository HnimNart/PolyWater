#include "scene_manager.hpp"

#include <algorithm>
#include <iostream>

#include <core/file_operations.hpp>

#include "core/math.hpp"
#include "core/timers.hpp"
#include "models/gltf_import.hpp"
#include "scene_definition.hpp"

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
  for (const auto& val : data.meshPaths)
  {
    std::string fullPath = core::findFile(val.path, searchDirs);
    std::vector<MeshID> newMeshIds =
        m_scene_resources.loadModel(fullPath, val.name);
    meshIdMap.insert(meshIdMap.end(), newMeshIds.begin(), newMeshIds.end());
  }

  if (data.instancesComplete)
  {
    m_scene_resources.clearInstances();
  }
  auto meshNames = m_scene_resources.meshMap();
  for (const std::string& name : data.removedMeshes)
  {
    meshNames.erase(name);
  }
  m_scene_resources.setMeshNames(std::move(meshNames));

  // Load Textures & Keep ID Mapping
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
    m_scene_resources.addTexture(val.name, fullPath,
                                 std::ranges::any_of(data.materials, isData));
  }

  // Create Materials & Keep ID Mapping
  for (const auto& matData : data.materials)
  {
    shaderio::Material info{};
    info.baseColorFactor = matData.baseColor;
    info.metallicFactor = fmaxf(1e-4f, matData.metallic);
    info.roughnessFactor = fmaxf(1e-3f, matData.roughness);
    info.emission = matData.emission;
    info.ior = matData.ior;
    info.sigma_t = matData.extinction;
    info.asymmetry = matData.asymmetry;
    info.checkerColor = matData.checkerColor;
    info.checkerScale = matData.checkerScale;
    info.alphaCutoff = matData.alphaCutoff;

    // Resolve Texture Index
    if (!matData.textureId.empty())
    {
      info.baseColorTextureIndex =
          m_scene_resources.getTextureIDFromName(matData.textureId);
    }
    if (!matData.normalTextureId.empty())
    {
      info.normalTextureIndex =
          m_scene_resources.getTextureIDFromName(matData.normalTextureId);
    }
    info.normalScale = matData.normalScale;
    if (!matData.metallicRoughnessTextureId.empty())
    {
      info.metallicRoughnessTextureIndex =
          m_scene_resources.getTextureIDFromName(
              matData.metallicRoughnessTextureId);
    }
    m_scene_resources.addMaterial(std::move(info), matData.name);
  }

  // Create Instances
  for (const auto& instData : data.instances)
  {
    shaderio::Instance inst{};
    inst.translation = instData.translation;
    inst.scale = instData.scale;
    inst.rotation = core::eulerToQuat(instData.rotation);
    inst.hit_group = instData.hitGroup;

    // Resolve Mesh ID
    inst.meshIndex = m_scene_resources.getMeshIDFromName(instData.meshId);
    if (inst.meshIndex == -1)
    {
      std::cerr << "Invalid Mesh Index for instance: " << instData.name
                << "[Skipping]" << std::endl;
      continue;
    }

    // Resolve Material ID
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
