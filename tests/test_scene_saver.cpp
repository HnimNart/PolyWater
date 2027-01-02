#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>

#include "scene/resources/scene_resources.hpp"
#include "scene/scene_loader.hpp"
#include "scene/scene_manager.hpp"
#include "scene/scene_saver.hpp"

TEST(SceneSaver, SavesLoadableSceneJson)
{
  scene::SceneDefinition expected;
  expected.addMesh("mesh", "models/mesh.gltf");
  expected.addTexture("albedo", "textures/albedo.png");
  expected.backgroundColor = {0.1f, 0.2f, 0.3f};
  expected.useSky = true;
  expected.camera.eye = {1.0f, 2.0f, 3.0f};
  expected.camera.center = {0.0f, 0.0f, 0.0f};
  expected.camera.up = {0.0f, 1.0f, 0.0f};
  expected.camera.clip = {0.01f, 100.0f};
  expected.envmap = {"env/studio.hdr", 2.0f, 45.0f, true};
  expected.materials.push_back({"material",
                                {0.3f, 0.4f, 0.5f, 1.0f},
                                0.7f,
                                0.2f,
                                {0.0f, 0.1f, 0.2f},
                                {1.4f, 1.4f, 1.4f},
                                "albedo"});
  expected.instances.push_back({"instance",
                                "mesh",
                                "material",
                                {1.0f, 2.0f, 3.0f},
                                {2.0f, 2.0f, 2.0f},
                                {0.0f, 90.0f, 0.0f},
                                MaterialType::eMirror});
  expected.lights.push_back({shaderio::LightType::ePoint,
                             {1.0f, 2.0f, 3.0f},
                             {0.5f, 0.6f, 0.7f},
                             4.0f});

  expected.materials[0].normalTextureId = "bumps";
  expected.materials[0].normalScale = 0.5f;
  expected.materials[0].metallicRoughnessTextureId = "metal";

  const auto filename =
      std::filesystem::temp_directory_path() /
      ("PolyWater_scene_saver_" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()) +
       ".json");
  scene::SceneSaver saver;
  ASSERT_TRUE(saver.save(filename, expected));

  scene::SceneLoader loader;
  scene::SceneDefinition actual;
  ASSERT_TRUE(loader.load(filename.string(), actual));
  std::filesystem::remove(filename);

  ASSERT_EQ(actual.meshPaths.size(), 1);
  EXPECT_EQ(actual.meshPaths[0].path, "models/mesh.gltf");
  ASSERT_EQ(actual.texturePaths.size(), 1);
  EXPECT_EQ(actual.texturePaths[0].name, "albedo");
  EXPECT_TRUE(actual.useSky);
  EXPECT_EQ(actual.camera.eye, expected.camera.eye);
  ASSERT_EQ(actual.materials.size(), 1);
  EXPECT_EQ(actual.materials[0].name, expected.materials[0].name);
  EXPECT_EQ(actual.materials[0].baseColor, expected.materials[0].baseColor);
  EXPECT_FLOAT_EQ(actual.materials[0].roughness,
                  expected.materials[0].roughness);
  EXPECT_EQ(actual.materials[0].textureId, "albedo");
  EXPECT_EQ(actual.materials[0].normalTextureId, "bumps");
  EXPECT_FLOAT_EQ(actual.materials[0].normalScale, 0.5f);
  EXPECT_EQ(actual.materials[0].metallicRoughnessTextureId, "metal");
  ASSERT_EQ(actual.instances.size(), 1);
  EXPECT_EQ(actual.instances[0].translation, expected.instances[0].translation);
  EXPECT_EQ(actual.instances[0].scale, expected.instances[0].scale);
  EXPECT_EQ(actual.instances[0].rotation, expected.instances[0].rotation);
  EXPECT_EQ(actual.instances[0].hitGroup, MaterialType::eMirror);
  ASSERT_EQ(actual.lights.size(), 1);
  EXPECT_EQ(actual.lights[0].type, shaderio::LightType::ePoint);
  EXPECT_FLOAT_EQ(actual.lights[0].intensity, 4.0f);
  EXPECT_TRUE(actual.envmap.useEnvMap);
  EXPECT_EQ(actual.envmap.path, "env/studio.hdr");
  EXPECT_FLOAT_EQ(actual.envmap.scale, 2.0f);
  EXPECT_FLOAT_EQ(actual.envmap.rotation, 45.0f);
}

TEST(SceneSaver, SavesCurrentRuntimeScene)
{
  scene::SceneDefinition source;
  source.addMesh("asset", "models/mesh.gltf");
  scene::SceneResourcesManager resources;
  shaderio::Material material{};
  material.baseColorFactor = {0.4f, 0.6f, 0.8f, 1.0f};
  material.roughnessFactor = 0.25f;
  material.baseColorTextureIndex = -1;
  material.checkerColor = {0.1f, 0.2f, 0.3f};
  material.checkerScale = 6.0f;
  material.alphaCutoff = 0.5f;
  material.sigma_t = {1.5f, 2.5f, 3.5f};
  material.asymmetry = {0.2f, 0.4f, 0.6f};
  const auto materialId = resources.addMaterial(std::move(material), "edited");

  shaderio::Instance instance{};
  instance.materialIndex = materialId;
  instance.translation = {1.0f, 2.0f, 3.0f};
  instance.hit_group = MaterialType::eMirror;
  resources.addInstance(std::move(instance), "object");

  shaderio::SceneInfo info = resources.sceneInfo();
  info.light.backgroundColor = {0.2f, 0.3f, 0.4f};
  info.light.useSky = true;
  shaderio::PunctualLight light{};
  light.type = shaderio::LightType::eSpot;
  light.position = {2.0f, 3.0f, 4.0f};
  light.color = {1.0f, 1.0f, 1.0f};
  light.intensity = 5.0f;
  light.direction = {0.6f, -0.8f, 0.0f};
  light.coneAngle = 0.35f;
  auto& sky = info.light.skySimpleParam;
  sky = {.sunDirection = {0.0f, 0.6f, 0.8f},
         .angularSizeOfLight = 0.1f,
         .sunColor = {0.9f, 0.8f, 0.7f},
         .glowSize = 0.2f,
         .skyColor = {0.1f, 0.2f, 0.9f},
         .glowIntensity = 0.3f,
         .horizonColor = {0.4f, 0.5f, 0.6f},
         .horizonSize = 0.7f,
         .groundColor = {0.3f, 0.2f, 0.1f},
         .glowSharpness = 5.0f,
         .directionUp = {0.0f, 0.0f, 1.0f},
         .sunIntensity = 2.0f,
         .lightRadiance = {11.0f, 12.0f, 13.0f},
         .brightness = 0.6f};
  resources.setSceneInfo(info, {light});

  core::CameraManipulator camera;
  camera.setLookat({5.0f, 6.0f, 7.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f});
  const auto filename =
      std::filesystem::temp_directory_path() /
      ("PolyWater_scene_snapshot_" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()) +
       ".json");
  scene::SceneSaver saver;
  ASSERT_TRUE(saver.save(filename, source, resources, camera));
  scene::SceneDefinition actual;
  scene::SceneLoader loader;
  ASSERT_TRUE(loader.load(filename.string(), actual));
  std::filesystem::remove(filename);

  ASSERT_EQ(actual.meshPaths.size(), 1);
  EXPECT_EQ(actual.meshPaths[0].path, "models/mesh.gltf");
  ASSERT_EQ(actual.materials.size(), 1);
  EXPECT_EQ(actual.materials[0].name, "edited");
  EXPECT_FLOAT_EQ(actual.materials[0].roughness, 0.25f);
  EXPECT_EQ(actual.materials[0].checkerColor, glm::vec3(0.1f, 0.2f, 0.3f));
  EXPECT_FLOAT_EQ(actual.materials[0].checkerScale, 6.0f);
  EXPECT_FLOAT_EQ(actual.materials[0].alphaCutoff, 0.5f);
  ASSERT_EQ(actual.instances.size(), 1);
  EXPECT_EQ(actual.instances[0].name, "object");
  EXPECT_EQ(actual.instances[0].materialId, "edited");
  EXPECT_EQ(actual.instances[0].translation, glm::vec3(1.0f, 2.0f, 3.0f));
  EXPECT_EQ(actual.instances[0].hitGroup, MaterialType::eMirror);
  EXPECT_EQ(actual.camera.eye, glm::vec3(5.0f, 6.0f, 7.0f));
  EXPECT_EQ(actual.backgroundColor, glm::vec3(0.2f, 0.3f, 0.4f));
  ASSERT_EQ(actual.lights.size(), 1);
  EXPECT_EQ(actual.lights[0].type, shaderio::LightType::eSpot);
  EXPECT_FLOAT_EQ(actual.lights[0].intensity, 5.0f);

  // Exactly the same, or a saved lightmap bake would look out of date
  scene::SceneManager loaded;
  actual.meshPaths.clear();
  actual.instances.clear();
  loaded.buildSceneFromDefinition(actual, {});
  const auto& loadedMaterial =
      loaded.sceneResourceManager().getMaterials().at(0);
  EXPECT_EQ(loadedMaterial.sigma_t, glm::vec3(1.5f, 2.5f, 3.5f));
  EXPECT_EQ(loadedMaterial.asymmetry, glm::vec3(0.2f, 0.4f, 0.6f));
  const auto& loadedLight =
      loaded.sceneResourceManager().getPunctualLights().at(0);
  EXPECT_EQ(loadedLight.direction, light.direction);
  EXPECT_EQ(loadedLight.coneAngle, light.coneAngle);
  const auto& loadedSky = loaded.sceneInfo().light.skySimpleParam;
  EXPECT_EQ(loadedSky.sunDirection, sky.sunDirection);
  EXPECT_EQ(loadedSky.angularSizeOfLight, sky.angularSizeOfLight);
  EXPECT_EQ(loadedSky.sunColor, sky.sunColor);
  EXPECT_EQ(loadedSky.glowSize, sky.glowSize);
  EXPECT_EQ(loadedSky.skyColor, sky.skyColor);
  EXPECT_EQ(loadedSky.glowIntensity, sky.glowIntensity);
  EXPECT_EQ(loadedSky.horizonColor, sky.horizonColor);
  EXPECT_EQ(loadedSky.horizonSize, sky.horizonSize);
  EXPECT_EQ(loadedSky.groundColor, sky.groundColor);
  EXPECT_EQ(loadedSky.glowSharpness, sky.glowSharpness);
  EXPECT_EQ(loadedSky.directionUp, sky.directionUp);
  EXPECT_EQ(loadedSky.sunIntensity, sky.sunIntensity);
  EXPECT_EQ(loadedSky.lightRadiance, sky.lightRadiance);
  EXPECT_EQ(loadedSky.brightness, sky.brightness);
}

TEST(SceneSaver, loadsLightsOfOlderFiles)
{
  const auto filename =
      std::filesystem::temp_directory_path() /
      ("PolyWater_older_lights_" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()) +
       ".json");
  std::ofstream(filename)
      << R"({"sceneInfo": {"lights": [{"type": "Point"}, {"type": "Spot"}]}})";
  scene::SceneDefinition actual;
  scene::SceneLoader loader;
  ASSERT_TRUE(loader.load(filename.string(), actual));
  std::filesystem::remove(filename);

  ASSERT_EQ(actual.lights.size(), 2);
  EXPECT_EQ(actual.lights[0].direction, glm::vec3(0.0f));
  EXPECT_EQ(actual.lights[1].direction, glm::vec3(0.0f, -1.0f, 0.0f));
  EXPECT_FLOAT_EQ(actual.lights[1].coneAngle, glm::radians(45.0f));
  EXPECT_EQ(actual.sky.sunIntensity, 1.0f);
}

TEST(SceneSaver, leavesOutRemovedTextures)
{
  scene::SceneDefinition source;
  source.addTexture("removed", "textures/removed.png");
  scene::SceneResourcesManager resources;
  const auto filename =
      std::filesystem::temp_directory_path() /
      ("PolyWater_removed_textures_" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()) +
       ".json");
  core::CameraManipulator camera;
  scene::SceneSaver saver;
  ASSERT_TRUE(saver.save(filename, source, resources, camera));
  scene::SceneDefinition actual;
  scene::SceneLoader loader;
  ASSERT_TRUE(loader.load(filename.string(), actual));
  std::filesystem::remove(filename);

  EXPECT_TRUE(actual.instancesComplete);
  EXPECT_TRUE(actual.instances.empty());
  EXPECT_TRUE(actual.texturePaths.empty());
}
