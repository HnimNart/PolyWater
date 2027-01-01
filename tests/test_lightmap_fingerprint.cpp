#include <gtest/gtest.h>

#include "scene/lightmap_fingerprint.hpp"
#include "scene/resources/scene_resources.hpp"
#include "scene_resources_test_access.hpp"

/**********************************************************/
TEST(LightmapFingerprint, TracksSceneInputsButNotCameraOrRuntimeLightmap)
/**********************************************************/
{
  scene::SceneResourcesManager resources;
  resources.init(nullptr);
  auto& scene = scene::SceneResourcesTestAccess::data(resources);
  scene.meshData.push_back({1, 2, 3});
  scene.meshes.resize(1);
  scene.meshes[0].rawBufferIndex = 0;
  scene.instances.resize(1);
  scene.instances[0].transform = glm::mat4(1);
  scene.materials.resize(1);
  const auto original = scene::lightmapFingerprint(resources);
  scene.sceneInfo.cameraPosition = glm::vec3(3, 4, 5);
  scene.instances[0].lightmapTextureIndex = 17;
  EXPECT_EQ(scene::lightmapFingerprint(resources), original);

  scene.instances[0].transform[3].x = 1;
  EXPECT_NE(scene::lightmapFingerprint(resources), original);
  scene.instances[0].transform = glm::mat4(1);
  EXPECT_EQ(scene::lightmapFingerprint(resources), original);
  scene.materials[0].emission.x = 2;
  EXPECT_NE(scene::lightmapFingerprint(resources), original);
  scene.materials[0].emission.x = 0;
  scene.meshData[0][1] = 9;
  EXPECT_NE(scene::lightmapFingerprint(resources), original);
}

/**********************************************************/
TEST(LightmapFingerprint, UvsTrackGeometryAndReceiversButNotLighting)
/**********************************************************/
{
  scene::SceneResourcesManager resources;
  resources.init(nullptr);
  auto& scene = scene::SceneResourcesTestAccess::data(resources);
  scene.meshData.push_back({1, 2, 3});
  scene.meshes.resize(1);
  scene.meshes[0].rawBufferIndex = 0;
  scene.instances.resize(1);
  scene.instances[0].transform = glm::mat4(1);
  scene.materials.resize(1);
  const auto original = scene::lightmapUvFingerprint(resources);

  scene.instances[0].transform[3].x = 2;
  scene.materials[0].emission.x = 3;
  scene.sceneInfo.light.backgroundColor.x = 1;
  EXPECT_EQ(scene::lightmapUvFingerprint(resources), original);

  scene.instances[0].hit_group = MaterialType::eDiffuse;
  const auto receiver = scene::lightmapUvFingerprint(resources);
  scene.instances[0].hit_group = MaterialType::eGltfPbr;
  EXPECT_NE(scene::lightmapUvFingerprint(resources), receiver);

  scene.instances[0].hit_group = MaterialType::eDiffuse;
  scene.meshData[0][1] = 9;
  EXPECT_NE(scene::lightmapUvFingerprint(resources), receiver);
}

/**********************************************************/
TEST(LightmapFingerprint, TracksWhichBufferAMeshUses)
/**********************************************************/
{
  scene::SceneResourcesManager resources;
  resources.init(nullptr);
  auto& scene = scene::SceneResourcesTestAccess::data(resources);
  scene.meshData = {{1, 2, 3}, {4, 5, 6}};
  scene.meshes.resize(3);
  scene.meshes[0].rawBufferIndex = 0;
  scene.meshes[1].rawBufferIndex = 1;
  scene.meshes[2].rawBufferIndex = 0;
  const auto original = scene::lightmapUvFingerprint(resources);

  scene.meshes[2].rawBufferIndex = 1;
  EXPECT_NE(scene::lightmapUvFingerprint(resources), original);
  scene.meshes[2].rawBufferIndex = 0;
  EXPECT_EQ(scene::lightmapUvFingerprint(resources), original);
  scene.meshData[1][2] = 9;
  EXPECT_NE(scene::lightmapUvFingerprint(resources), original);
}
