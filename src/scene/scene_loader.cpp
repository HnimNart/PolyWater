#include "scene_loader.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unordered_map>

#include <nlohmann/json.hpp>

#include "core/logger.hpp"
#include "core/string_utils.hpp"
#include "core/timers.hpp"
#include "scene_definition.hpp"

namespace scene
{

// Helper macro for cleaner JSON lookups with default values
#define JSON_VAL(jsonObj, key, defaultVal)                                     \
  (jsonObj.contains(key) ? jsonObj[key].get<decltype(defaultVal)>()            \
                         : defaultVal)

using json = nlohmann::json;

// Internal typedefs for cleaner map signatures
using IDMap = std::unordered_map<std::string, int>;

/**********************************************************/
static void addKeys(const json& object, std::set<std::string>& keys)
/**********************************************************/
{
  for (const auto& [key, value] : object.items())
  {
    keys.insert(key);
  }
}

/**********************************************************/
bool SceneLoader::load(const std::string& filepath,
                       SceneDefinition& outScene)
/**********************************************************/
{
  SCOPED_TIMER(
      fmt::format("Loaded scene file: {}", core::getFilename(filepath)));
  std::ifstream file(filepath);
  if (!file.is_open())
  {
    LOGE("[SceneLoader] Error: Could not open file %s\n", filepath.c_str());
    return false;
  }
  else
  {
  }

  // Clear any old data
  outScene.clear();

  try
  {
    json j;
    file >> j;

    // Assets (Populates meshMap and texMap)
    if (j.contains("assets"))
    {
      parseAssets(j["assets"], outScene);
    }

    // Materials (Uses texMap, populates matMap)
    if (j.contains("materials"))
    {
      parseMaterials(j["materials"], outScene);
    }

    // Instances (Uses meshMap and matMap)
    if (j.contains("instances"))
    {
      parseInstances(j["instances"], outScene);
      outScene.instancesComplete = JSON_VAL(j, "instancesComplete", false);
    }

    // Global Scene Info
    if (j.contains("sceneInfo"))
    {
      parseSceneInfo(j["sceneInfo"], outScene);
    }
  }
  catch (const json::parse_error& e)
  {
    LOGE("[SceneLoader] JSON Parse Error in %s: %s\n", filepath.c_str(),
         e.what());
    return false;
  }

  return true;
}

/**********************************************************/
void SceneLoader::parseAssets(const json& j, SceneDefinition& scene)
/**********************************************************/
{
  // Meshes
  if (j.contains("meshes"))
  {
    for (auto& [key, val] : j["meshes"].items())
    {
      if (val.is_object())
      {
        scene.meshPaths.push_back(
            {.name = key,
             .path = val.at("path").get<std::string>(),
             .importGltf = JSON_VAL(val, "importGltf", false)});
        continue;
      }
      std::string path = val.get<std::string>();
      int id = scene.addMesh(key, path);
    }
  }
  // Names of the files above in loading order, if that is not by name
  const auto order = JSON_VAL(j, "meshOrder", std::vector<std::string>{});
  std::ranges::stable_sort(scene.meshPaths, {}, [&order](const DataMesh& mesh)
                           { return std::ranges::find(order, mesh.name); });
  scene.removedMeshes =
      JSON_VAL(j, "removedMeshes", std::vector<std::string>{});

  // Textures
  if (j.contains("textures"))
  {
    for (auto& [key, val] : j["textures"].items())
    {
      std::string path = val.get<std::string>();
      int id = scene.addTexture(key, path);
    }
  }
}

/**********************************************************/
void SceneLoader::parseMaterials(const json& j, SceneDefinition& scene)
/**********************************************************/
{
  for (const auto& matJson : j)
  {
    DataMaterial mat;

    // Basic Properties
    mat.name = JSON_VAL(matJson, "id", std::string("Material"));
    mat.baseColor =
        parseVec4(matJson.value("baseColor", json::array()), glm::vec4(1.0f));
    mat.metallic = JSON_VAL(matJson, "metallic", 1.0f);
    mat.roughness = JSON_VAL(matJson, "roughness", 1.0f);
    mat.emission =
        parseVec3(matJson.value("emission", json::array()), glm::vec4(0.0f));
    mat.ior = parseVec3(matJson.value("ior", json::array()), glm::vec3(1.5f));
    mat.extinction =
        parseVec3(matJson.value("extinction", json::array()), mat.extinction);
    mat.asymmetry =
        parseVec3(matJson.value("asymmetry", json::array()), mat.asymmetry);
    mat.alphaCutoff = JSON_VAL(matJson, "alphaCutoff", 0.0f);

    if (matJson.contains("checker"))
    {
      const auto& checker = matJson["checker"];
      mat.checkerScale = JSON_VAL(checker, "scale", 8.0f);
      mat.checkerColor =
          parseVec3(checker.value("color", json::array()), mat.checkerColor);
    }

    // Texture Resolution
    if (matJson.contains("textureId"))
    {
      std::string texName = matJson["textureId"];
      mat.textureId = texName;
    }
    mat.normalTextureId = JSON_VAL(matJson, "normalTextureId", std::string());
    mat.normalScale = JSON_VAL(matJson, "normalScale", 1.0f);
    mat.metallicRoughnessTextureId =
        JSON_VAL(matJson, "metallicRoughnessTextureId", std::string());

    addKeys(matJson, mat.givenKeys);

    // Add to SceneDefinition
    scene.materials.push_back(mat);
  }
}

/**********************************************************/
void SceneLoader::parseInstances(const json& j, SceneDefinition& scene)
/**********************************************************/
{
  for (const auto& instJson : j)
  {
    DataInstance inst;
    inst.name = JSON_VAL(instJson, "name", std::string("Instance"));

    // Resolve Mesh Index
    std::string meshName = JSON_VAL(instJson, "meshId", std::string(""));
    inst.meshId = meshName;

    // Resolve Material Index
    inst.materialId = JSON_VAL(instJson, "materialId", std::string(""));

    // Transforms
    if (instJson.contains("transform"))
    {
      const auto& t = instJson["transform"];
      inst.translation =
          parseVec3(t.value("translate", json::array()), glm::vec3(0.0f));
      inst.scale = parseVec3(t.value("scale", json::array()), glm::vec3(1.0f));
      inst.rotation =
          parseVec3(t.value("rotate", json::array()), glm::vec3(0.0f));
      addKeys(t, inst.givenKeys);
    }

    // Custom Properties
    std::string hitGroupStr =
        JSON_VAL(instJson, "hitGroup", std::string("Dielectrics"));
    inst.hitGroup = parseHitGroup(hitGroupStr);
    addKeys(instJson, inst.givenKeys);

    scene.instances.push_back(inst);
  }
}

/**********************************************************/
void SceneLoader::parseSceneInfo(const json& j, SceneDefinition& scene)
/**********************************************************/
{
  scene.useSky = JSON_VAL(j, "useSky", false);

  // Angles are in radians, so that they load exactly as they were saved
  if (j.contains("sky"))
  {
    const auto& s = j["sky"];
    shaderio::SkySimpleParameters& sky = scene.sky;
    sky.sunDirection =
        parseVec3(s.value("sunDirection", json::array()), sky.sunDirection);
    sky.angularSizeOfLight =
        JSON_VAL(s, "angularSizeOfLight", sky.angularSizeOfLight);
    sky.sunColor = parseVec3(s.value("sunColor", json::array()), sky.sunColor);
    sky.glowSize = JSON_VAL(s, "glowSize", sky.glowSize);
    sky.skyColor = parseVec3(s.value("skyColor", json::array()), sky.skyColor);
    sky.glowIntensity = JSON_VAL(s, "glowIntensity", sky.glowIntensity);
    sky.horizonColor =
        parseVec3(s.value("horizonColor", json::array()), sky.horizonColor);
    sky.horizonSize = JSON_VAL(s, "horizonSize", sky.horizonSize);
    sky.groundColor =
        parseVec3(s.value("groundColor", json::array()), sky.groundColor);
    sky.glowSharpness = JSON_VAL(s, "glowSharpness", sky.glowSharpness);
    sky.directionUp =
        parseVec3(s.value("directionUp", json::array()), sky.directionUp);
    sky.sunIntensity = JSON_VAL(s, "sunIntensity", sky.sunIntensity);
    sky.lightRadiance =
        parseVec3(s.value("lightRadiance", json::array()), sky.lightRadiance);
    sky.brightness = JSON_VAL(s, "brightness", sky.brightness);
  }

  if (j.contains("backgroundColor"))
  {
    scene.backgroundColor = parseVec3(j["backgroundColor"]);
  }

  // Camera
  if (j.contains("camera"))
  {
    const auto& c = j["camera"];
    scene.camera.eye =
        parseVec3(c.value("eye", json::array()), glm::vec3(0, 0, 5));
    scene.camera.center =
        parseVec3(c.value("center", json::array()), glm::vec3(0));
    scene.camera.up =
        parseVec3(c.value("up", json::array()), glm::vec3(0, 1, 0));
    scene.camera.clip =
        parseVec2(c.value("clip", json::array()), glm::vec2(0.01f, 100.0f));
  }

  // --- Environment Map ---
  if (j.contains("envmap"))
  {
    const auto& env = j["envmap"];
    scene.envmap.path = JSON_VAL(env, "file", std::string(""));
    scene.envmap.scale = JSON_VAL(env, "scale", 1.0f);

    // Rotation is often easier to pass as a single float (degrees)
    // or a Vec3 for full orientation control
    scene.envmap.rotation = JSON_VAL(env, "rotation", 0.0f);

    // Ensure we flag that an envmap should be loaded/used
    if (!scene.envmap.path.empty())
    {
      scene.envmap.useEnvMap = true;
    }
  }

  // Lights
  if (j.contains("lights"))
  {
    for (const auto& l : j["lights"])
    {
      DataLight light;
      light.position = parseVec3(l.value("position", json::array()));
      light.color = parseVec3(l.value("color", json::array()), glm::vec3(1.0f));
      light.intensity = JSON_VAL(l, "intensity", 1.0f);

      std::string typeStr = JSON_VAL(l, "type", std::string("Point"));
      light.type = parseLightType(typeStr);

      // Older files don't have these. Point lights keep zeros, because the
      // values are part of the key of a saved lightmap bake.
      if (light.type != shaderio::LightType::ePoint)
      {
        light.direction = glm::vec3(0.0f, -1.0f, 0.0f);
        light.coneAngle = glm::radians(45.0f);
      }
      light.direction =
          parseVec3(l.value("direction", json::array()), light.direction);
      light.coneAngle = JSON_VAL(l, "coneAngle", light.coneAngle);

      scene.lights.push_back(light);
    }
  }
}

// -------------------------------------------------------------------------
// Helpers
// -------------------------------------------------------------------------

/**********************************************************/
glm::vec3 SceneLoader::parseVec3(const json& j, const glm::vec3& defaultValue)
/**********************************************************/
{
  if (j.is_array() && j.size() >= 3)
  {
    return glm::vec3(j[0], j[1], j[2]);
  }
  return defaultValue;
}

/**********************************************************/
glm::vec4 SceneLoader::parseVec4(const json& j, const glm::vec4& defaultValue)
/**********************************************************/
{
  if (j.is_array() && j.size() >= 4)
  {
    return glm::vec4(j[0], j[1], j[2], j[3]);
  }
  return defaultValue;
}

/**********************************************************/
glm::vec2 SceneLoader::parseVec2(const json& j, const glm::vec2& defaultValue)
/**********************************************************/
{
  if (j.is_array() && j.size() >= 2)
  {
    return glm::vec2(j[0], j[1]);
  }
  return defaultValue;
}

/**********************************************************/
MaterialType SceneLoader::parseHitGroup(const std::string& type)
/**********************************************************/
{
  if (type == "Mirror")
    return MaterialType::eMirror;
  if (type == "Dielectrics")
    return MaterialType::eDieletrics;
  if (type == "Gltf")
    return MaterialType::eGltfPbr;
  if (type == "Diffuse")
    return MaterialType::eDiffuse;
  if (type == "Volumetric")
    return MaterialType::eVolumetric;
  if (type == "Normals")
    return MaterialType::eNormals;
  if (type == "Emissive")
    return MaterialType::eEmissive;

  throw std::runtime_error("[SceneLoader] Unknown hit group type: " + type);
}

/**********************************************************/
shaderio::LightType SceneLoader::parseLightType(const std::string& type)
/**********************************************************/
{
  if (type == "Point")
    return shaderio::LightType::ePoint;
  if (type == "Directional")
    return shaderio::LightType::eDirectional;
  if (type == "Spot")
    return shaderio::LightType::eSpot;

  throw std::runtime_error("[SceneLoader] Unknown light type: " + type);
}

}  // namespace scene
