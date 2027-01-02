#include "scene_saver.hpp"

#include <algorithm>
#include <fstream>

#include <glm/gtx/quaternion.hpp>
#include <nlohmann/json.hpp>

#include "core/camera.hpp"
#include "core/logger.hpp"
#include "resources/scene_resources.hpp"

namespace
{

using json = nlohmann::json;

scene::SceneDefinition currentSceneDefinition(
    const scene::SceneDefinition& source,
                                  const scene::SceneResourcesManager& resources,
                                  const core::CameraManipulator& camera)
{
  scene::SceneDefinition data = source;

  const auto namesById = [](const auto& nameMap)
  {
    size_t count = 0;
    for (const auto& [name, id] : nameMap)
    {
      count = std::max(count, static_cast<size_t>(id) + 1);
    }

    std::vector<std::string> names(count);
    for (const auto& [name, id] : nameMap)
    {
      names[id] = name;
    }
    return names;
  };

  const auto materialNames = namesById(resources.materialMap());
  const auto instanceNames = namesById(resources.instanceMap());
  const auto textureNames = namesById(resources.textureMap());
  const auto meshNames = namesById(resources.meshMap());
  const auto textureName = [&textureNames](int index)
  {
    return index > 0 && static_cast<size_t>(index) < textureNames.size()
               ? textureNames[index]
               : std::string{};
  };

  for (const std::string& name : resources.meshSourceNames())
  {
    const auto existing = std::find_if(
        data.meshPaths.begin(), data.meshPaths.end(),
        [&name](const scene::DataMesh& mesh) { return mesh.name == name; });
    if (existing == data.meshPaths.end())
    {
      data.addMesh(name, resources.meshSourcePaths().at(name));
    }
  }
  for (const auto& [name, path] : resources.textureSourcePaths())
  {
    // Removed ones keep their path here, and are filtered out below
    const auto existing =
        std::find_if(data.texturePaths.begin(), data.texturePaths.end(),
                     [&name](const scene::DataTexture& texture)
                     { return texture.name == name; });
    if (existing == data.texturePaths.end())
    {
      data.addTexture(name, path);
    }
  }

  std::erase_if(data.texturePaths,
                [&resources](const scene::DataTexture& texture)
                { return !resources.textureMap().contains(texture.name); });
  data.removedMeshes = resources.removedMeshNames();

  data.materials.resize(resources.getMaterials().size());
  for (size_t i = 0; i < data.materials.size(); ++i)
  {
    auto& saved = data.materials[i];
    const auto& material = resources.getMaterials()[i];
    saved.name = i < materialNames.size() && !materialNames[i].empty()
                     ? materialNames[i]
                     : "Material_" + std::to_string(i);
    saved.baseColor = material.baseColorFactor;
    saved.metallic = material.metallicFactor;
    saved.roughness = material.roughnessFactor;
    saved.emission = material.emission;
    saved.ior = material.ior;
    saved.extinction = material.sigma_t;
    saved.asymmetry = material.asymmetry;
    saved.checkerColor = material.checkerColor;
    saved.checkerScale = material.checkerScale;
    saved.alphaCutoff = material.alphaCutoff;
    saved.textureId = textureName(material.baseColorTextureIndex);
    saved.normalTextureId = textureName(material.normalTextureIndex);
    saved.normalScale = material.normalScale;
    saved.metallicRoughnessTextureId =
        textureName(material.metallicRoughnessTextureIndex);
  }

  data.instancesComplete = true;
  data.instances.resize(resources.getInstances().size());
  for (size_t i = 0; i < data.instances.size(); ++i)
  {
    auto& saved = data.instances[i];
    const auto& instance = resources.getInstances()[i];
    saved.name = i < instanceNames.size() ? instanceNames[i] : std::string{};
    if (saved.name.empty())
    {
      saved.name = "Instance_" + std::to_string(i);
    }
    if (instance.meshIndex < meshNames.size())
    {
      saved.meshId = meshNames[instance.meshIndex];
    }
    if (instance.materialIndex < materialNames.size())
    {
      saved.materialId = materialNames[instance.materialIndex];
    }
    saved.translation = instance.translation;
    saved.scale = instance.scale;
    saved.rotation = glm::degrees(
        glm::eulerAngles(glm::quat(instance.rotation.w, instance.rotation.x,
                                   instance.rotation.y, instance.rotation.z)));
    saved.hitGroup = instance.hit_group;
  }

  const auto& info = resources.sceneInfo();
  data.backgroundColor = info.light.backgroundColor;
  data.useSky = info.light.useSky;
  data.sky = info.light.skySimpleParam;
  data.envmap.useEnvMap = info.light.useEnv;
  if (!resources.envmapSourcePath().empty())
  {
    data.envmap.path = resources.envmapSourcePath().string();
  }
  data.envmap.scale = info.light.envmapLight.scale;
  data.envmap.rotation = info.light.envmapLight.rotationAzimuthDegree;

  data.lights.clear();
  for (const auto& light : resources.getPunctualLights())
  {
    data.lights.push_back({light.type, light.position, light.color,
                           light.intensity, light.direction, light.coneAngle});
  }

  const auto currentCamera = camera.getCamera();
  data.camera.eye = currentCamera.eye;
  data.camera.center = currentCamera.ctr;
  data.camera.up = currentCamera.up;
  data.camera.clip = currentCamera.clip;
  return data;
}

json toJson(const glm::vec2& value)
{
  return json::array({value.x, value.y});
}

json toJson(const glm::vec3& value)
{
  return json::array({value.x, value.y, value.z});
}

json toJson(const glm::vec4& value)
{
  return json::array({value.x, value.y, value.z, value.w});
}

const char* hitGroupName(MaterialType hitGroup)
{
  switch (hitGroup)
  {
    case MaterialType::eDiffuse:
      return "Diffuse";
    case MaterialType::eGltfPbr:
      return "Gltf";
    case MaterialType::eNormals:
      return "Normals";
    case MaterialType::eDieletrics:
      return "Dielectrics";
    case MaterialType::eMirror:
      return "Mirror";
    case MaterialType::eVolumetric:
      return "Volumetric";
    case MaterialType::eEmissive:
      return "Emissive";
    case MaterialType::eCount:
      break;
  }
  return "Dielectrics";
}

const char* lightTypeName(shaderio::LightType type)
{
  switch (type)
  {
    case shaderio::LightType::ePoint:
      return "Point";
    case shaderio::LightType::eSpot:
      return "Spot";
    case shaderio::LightType::eDirectional:
      return "Directional";
    case shaderio::LightType::eAreaLight:
    case shaderio::LightType::eEnvironment:
      break;
  }
  return "Point";
}

json makeJson(const scene::SceneDefinition& data)
{
  json root;
  auto& assets = root["assets"];
  assets["meshes"] = json::object();
  for (const auto& mesh : data.meshPaths)
  {
    assets["meshes"][mesh.name] = mesh.path;
  }
  // JSON objects are sorted by key
  if (!std::ranges::is_sorted(data.meshPaths, {}, &scene::DataMesh::name))
  {
    assets["meshOrder"] = json::array();
    for (const auto& mesh : data.meshPaths)
    {
      assets["meshOrder"].push_back(mesh.name);
    }
  }
  assets["textures"] = json::object();
  for (const auto& texture : data.texturePaths)
  {
    assets["textures"][texture.name] = texture.path;
  }

  if (!data.removedMeshes.empty())
  {
    assets["removedMeshes"] = data.removedMeshes;
  }

  auto& sceneInfo = root["sceneInfo"];
  sceneInfo["backgroundColor"] = toJson(data.backgroundColor);
  sceneInfo["useSky"] = data.useSky;
  sceneInfo["sky"] = {
      {"sunDirection", toJson(data.sky.sunDirection)},
      {"angularSizeOfLight", data.sky.angularSizeOfLight},
      {"sunColor", toJson(data.sky.sunColor)},
      {"glowSize", data.sky.glowSize},
      {"skyColor", toJson(data.sky.skyColor)},
      {"glowIntensity", data.sky.glowIntensity},
      {"horizonColor", toJson(data.sky.horizonColor)},
      {"horizonSize", data.sky.horizonSize},
      {"groundColor", toJson(data.sky.groundColor)},
      {"glowSharpness", data.sky.glowSharpness},
      {"directionUp", toJson(data.sky.directionUp)},
      {"sunIntensity", data.sky.sunIntensity},
      {"lightRadiance", toJson(data.sky.lightRadiance)},
      {"brightness", data.sky.brightness},
  };
  sceneInfo["camera"] = {
      {"eye", toJson(data.camera.eye)},
      {"center", toJson(data.camera.center)},
      {"up", toJson(data.camera.up)},
      {"clip", toJson(data.camera.clip)},
  };
  if (data.envmap.useEnvMap)
  {
    sceneInfo["envmap"] = {
        {"file", data.envmap.path},
        {"scale", data.envmap.scale},
        {"rotation", data.envmap.rotation},
    };
  }

  sceneInfo["lights"] = json::array();
  for (const auto& light : data.lights)
  {
    sceneInfo["lights"].push_back({
        {"type", lightTypeName(light.type)},
        {"position", toJson(light.position)},
        {"color", toJson(light.color)},
        {"intensity", light.intensity},
        {"direction", toJson(light.direction)},
        {"coneAngle", light.coneAngle},
    });
  }

  root["materials"] = json::array();
  for (const auto& material : data.materials)
  {
    json item = {
        {"id", material.name},
        {"baseColor", toJson(material.baseColor)},
        {"metallic", material.metallic},
        {"roughness", material.roughness},
        {"emission", toJson(material.emission)},
        {"ior", toJson(material.ior)},
        {"extinction", toJson(material.extinction)},
        {"asymmetry", toJson(material.asymmetry)},
    };
    if (!material.textureId.empty())
    {
      item["textureId"] = material.textureId;
    }
    if (!material.normalTextureId.empty())
    {
      item["normalTextureId"] = material.normalTextureId;
    }
    if (material.normalScale != 1.0f)
    {
      item["normalScale"] = material.normalScale;
    }
    if (!material.metallicRoughnessTextureId.empty())
    {
      item["metallicRoughnessTextureId"] = material.metallicRoughnessTextureId;
    }
    if (material.checkerScale > 0.0f)
    {
      item["checker"] = {{"scale", material.checkerScale},
                         {"color", toJson(material.checkerColor)}};
    }
    if (material.alphaCutoff > 0.0f)
    {
      item["alphaCutoff"] = material.alphaCutoff;
    }
    root["materials"].push_back(std::move(item));
  }

  if (data.instancesComplete)
  {
    root["instancesComplete"] = true;
  }
  root["instances"] = json::array();
  for (const auto& instance : data.instances)
  {
    root["instances"].push_back({
        {"name", instance.name},
        {"meshId", instance.meshId},
        {"materialId", instance.materialId},
        {"transform",
         {
             {"translate", toJson(instance.translation)},
             {"scale", toJson(instance.scale)},
             {"rotate", toJson(instance.rotation)},
         }},
        {"hitGroup", hitGroupName(instance.hitGroup)},
    });
  }

  return root;
}

}  // namespace

namespace scene
{

bool SceneSaver::save(const std::filesystem::path& filepath,
                      const SceneDefinition& source,
                      const SceneResourcesManager& resources,
                      const core::CameraManipulator& camera) const
{
  return save(filepath, currentSceneDefinition(source, resources, camera));
}

bool SceneSaver::save(const std::filesystem::path& filepath,
                      const SceneDefinition& data) const
{
  std::ofstream file(filepath);
  if (!file.is_open())
  {
    LOGE("[SceneSaver] Error: Could not open file %s\n",
         filepath.string().c_str());
    return false;
  }

  try
  {
    file << makeJson(data).dump(2) << '\n';
    if (!file)
    {
      LOGE("[SceneSaver] Error: Failed while writing file %s\n",
           filepath.string().c_str());
      return false;
    }
  }
  catch (const std::exception& e)
  {
    LOGE("[SceneSaver] Error: Could not serialize %s: %s\n",
         filepath.string().c_str(), e.what());
    return false;
  }

  return true;
}

}  // namespace scene
