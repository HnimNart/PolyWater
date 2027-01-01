#include <gtest/gtest.h>

#include "scene/resources/scene_resources.hpp"
#include "scene/scene_stats.hpp"
#include "scene_resources_test_access.hpp"

namespace
{

/**********************************************************/
shaderio::MeshPrimitive makeMesh(uint32_t triangles, uint32_t vertices,
                                 uint32_t meshlets)
/**********************************************************/
{
  shaderio::MeshPrimitive mesh{};
  mesh.triMesh.indices.count = triangles * 3;
  mesh.triMesh.positions.count = vertices;
  mesh.meshlet.meshlets.count = meshlets;
  mesh.bbox = shaderio::BoundingBox(glm::vec3(-1.0f), glm::vec3(1.0f));
  return mesh;
}

/**********************************************************/
shaderio::Instance makeInstance(uint32_t mesh, const glm::vec3& translation,
                                float scale)
/**********************************************************/
{
  shaderio::Instance instance{};
  instance.meshIndex = mesh;
  instance.transform = glm::scale(glm::translate(glm::mat4(1.0f), translation),
                                  glm::vec3(scale));
  return instance;
}

}  // namespace

/**********************************************************/
TEST(SceneStats, countsInstancedAndUniqueGeometry)
/**********************************************************/
{
  scene::SceneResourcesManager resources;
  auto& scene = scene::SceneResourcesTestAccess::data(resources);
  scene.meshes = {makeMesh(12, 24, 1), makeMesh(100, 60, 3), makeMesh(7, 9, 1)};
  scene.instances = {makeInstance(0, glm::vec3(0.0f), 1.0f),
                     makeInstance(0, glm::vec3(0.0f), 1.0f),
                     makeInstance(1, glm::vec3(0.0f), 1.0f)};

  const auto stats = scene::computeSceneStats(resources);
  EXPECT_EQ(stats.placed.triangles, 124u);
  EXPECT_EQ(stats.placed.vertices, 108u);
  EXPECT_EQ(stats.placed.meshlets, 5u);
  EXPECT_EQ(stats.loaded.triangles, 119u);
  EXPECT_EQ(stats.loaded.vertices, 93u);
  EXPECT_EQ(stats.loaded.meshlets, 5u);
  EXPECT_EQ(stats.instances, 3u);
  EXPECT_EQ(stats.meshes, 3u);
  EXPECT_EQ(stats.unusedMeshes, 1u);
}

/**********************************************************/
TEST(SceneStats, boundsFollowInstanceTransforms)
/**********************************************************/
{
  scene::SceneResourcesManager resources;
  auto& scene = scene::SceneResourcesTestAccess::data(resources);
  scene.meshes = {makeMesh(12, 24, 1)};
  scene.instances = {makeInstance(0, glm::vec3(10.0f, 0.0f, 0.0f), 2.0f),
                     makeInstance(0, glm::vec3(0.0f, -5.0f, 0.0f), 1.0f)};

  const auto stats = scene::computeSceneStats(resources);
  EXPECT_EQ(stats.bounds.min, glm::vec3(-1.0f, -6.0f, -2.0f));
  EXPECT_EQ(stats.bounds.max, glm::vec3(12.0f, 2.0f, 2.0f));
}

/**********************************************************/
TEST(SceneStats, countsLightsByType)
/**********************************************************/
{
  scene::SceneResourcesManager resources;
  auto& lights =
      scene::SceneResourcesTestAccess::data(resources).punctualLights;
  lights.resize(4);
  lights[0].type = shaderio::LightType::ePoint;
  lights[1].type = shaderio::LightType::eSpot;
  lights[2].type = shaderio::LightType::eDirectional;
  lights[3].type = shaderio::LightType::ePoint;

  const auto stats = scene::computeSceneStats(resources);
  EXPECT_EQ(stats.pointLights, 2u);
  EXPECT_EQ(stats.spotLights, 1u);
  EXPECT_EQ(stats.directionalLights, 1u);
}

/**********************************************************/
TEST(SceneStats, handlesEmptySceneAndMissingMeshes)
/**********************************************************/
{
  scene::SceneResourcesManager resources;
  scene::SceneResourcesTestAccess::data(resources).instances = {
      makeInstance(5, glm::vec3(0.0f), 1.0f)};

  const auto stats = scene::computeSceneStats(resources);
  EXPECT_EQ(stats.instances, 1u);
  EXPECT_EQ(stats.placed.triangles, 0u);
  EXPECT_GT(stats.bounds.min.x, stats.bounds.max.x);
  EXPECT_EQ(stats.meshBytes, 0u);
}
