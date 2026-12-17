#include <gtest/gtest.h>

#include <cstring>
#include <atomic>
#include <stdexcept>

#include <glm/glm.hpp>

#include "scene/lightmap/lightmap_uv.hpp"
#include "scene/resources/scene.hpp"

/**********************************************************/
TEST(LightmapUv, PreservesTriangleVerticesAndGeneratesNormalizedUvs)
/**********************************************************/
{
  const std::vector<glm::vec3> positions = {
      {0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}};
  const std::vector<uint32_t> indices = {0, 1, 2, 0, 2, 3, 0, 4, 1};
  const auto mesh = scene::generateLightmapUvs(positions, indices, 128, 2);

  ASSERT_EQ(mesh.indices.size(), indices.size());
  ASSERT_GT(mesh.width, 0u);
  ASSERT_GT(mesh.height, 0u);
  for (size_t i = 0; i < indices.size(); ++i)
  {
    ASSERT_LT(mesh.indices[i], mesh.vertices.size());
    const auto& vertex = mesh.vertices[mesh.indices[i]];
    EXPECT_EQ(vertex.sourceVertex, indices[i]);
    EXPECT_GE(vertex.uv.x, 0.0f);
    EXPECT_LE(vertex.uv.x, 1.0f);
    EXPECT_GE(vertex.uv.y, 0.0f);
    EXPECT_LE(vertex.uv.y, 1.0f);
  }
}

/**********************************************************/
TEST(LightmapUv, SkipsDegenerateTrianglesAndRejectsInvalidGeometry)
/**********************************************************/
{
  const std::vector<glm::vec3> positions = {
      {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {2, 0, 0}};
  const std::vector<uint32_t> outOfRange = {0, 1, 3};
  const std::vector<uint32_t> mixed = {0, 1, 2, 0, 1, 3};
  const std::vector<uint32_t> degenerate = {0, 1, 3};
  EXPECT_THROW(scene::generateLightmapUvs(positions, outOfRange, 128, 2),
               std::invalid_argument);
  const auto mesh = scene::generateLightmapUvs(positions, mixed, 128, 2);
  EXPECT_EQ(mesh.skippedDegenerateTriangles, 1u);
  EXPECT_EQ(mesh.indices.size(), 3u);
  EXPECT_THROW(scene::generateLightmapUvs(positions, degenerate, 128, 2),
               std::invalid_argument);
}

/**********************************************************/
TEST(LightmapUv, AllowsUnusedInputVertices)
/**********************************************************/
{
  const std::vector<glm::vec3> positions = {
      {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {3, 3, 3}};
  const std::vector<uint32_t> indices = {0, 1, 2};
  const auto mesh = scene::generateLightmapUvs(positions, indices, 128, 2);
  ASSERT_EQ(mesh.indices.size(), indices.size());
  for (size_t i = 0; i < indices.size(); ++i)
    EXPECT_EQ(mesh.vertices[mesh.indices[i]].sourceVertex, indices[i]);
}

/**********************************************************/
TEST(LightmapUv, ReportsAtlasProgress)
/**********************************************************/
{
  const std::vector<glm::vec3> positions = {
      {0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  const std::vector<uint32_t> indices = {0, 1, 2};
  std::atomic<int> calls{0};
  scene::generateLightmapUvs(positions, indices, 128, 2,
                             [&](int category, int percent) {
                               EXPECT_GE(category, 0);
                               EXPECT_LE(category, 3);
                               EXPECT_GE(percent, 0);
                               EXPECT_LE(percent, 100);
                               ++calls;
                               return true;
                             });
  EXPECT_GT(calls.load(), 0);
}

/**********************************************************/
TEST(LightmapUv, CancellationDoesNotProduceAnAtlas)
/**********************************************************/
{
  const std::vector<glm::vec3> positions = {
      {0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  const std::vector<uint32_t> indices = {0, 1, 2};
  EXPECT_THROW(scene::generateLightmapUvs(
                   positions, indices, 128, 2,
                   [](int, int) { return false; }),
               std::runtime_error);
}

/**********************************************************/
TEST(LightmapUv, SplitsSeamsAndKeepsSourceVertexReferences)
/**********************************************************/
{
  const std::vector<glm::vec3> positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0},
                                            {0, 1, 0}, {0, 0, 1}, {1, 0, 1},
                                            {1, 1, 1}, {0, 1, 1}};
  const std::vector<uint32_t> indices = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7,
                                         0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5,
                                         2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7};
  const auto mesh = scene::generateLightmapUvs(positions, indices, 128, 2);

  ASSERT_GT(mesh.vertices.size(), positions.size());
  ASSERT_EQ(mesh.indices.size(), indices.size());
  for (size_t i = 0; i < indices.size(); ++i)
  {
    ASSERT_LT(mesh.indices[i], mesh.vertices.size());
    EXPECT_EQ(mesh.vertices[mesh.indices[i]].sourceVertex, indices[i]);
  }
}

/**********************************************************/
TEST(LightmapUv, ReadsInterleavedMeshAndRejectsBadBufferViews)
/**********************************************************/
{
  struct Vertex
  {
    glm::vec3 position;
    glm::vec2 materialUv;
  };
  const std::vector<Vertex> vertices = {
      {{0, 0, 0}, {0, 0}}, {{1, 0, 0}, {1, 0}}, {{0, 1, 0}, {0, 1}}};
  const std::vector<uint16_t> indices = {0, 1, 2};
  scene::Scene scene;
  scene.meshData.emplace_back(sizeof(Vertex) * vertices.size() +
                              sizeof(uint16_t) * indices.size());
  auto& bytes = scene.meshData.back();
  std::memcpy(bytes.data(), vertices.data(), sizeof(Vertex) * vertices.size());
  std::memcpy(bytes.data() + sizeof(Vertex) * vertices.size(), indices.data(),
              sizeof(uint16_t) * indices.size());

  shaderio::MeshPrimitive primitive{};
  primitive.rawBufferIndex = 0;
  primitive.indexType = IndexType16;
  primitive.triMesh.positions = {0, 3, sizeof(Vertex)};
  primitive.triMesh.indices = {uint32_t(sizeof(Vertex) * vertices.size()), 3,
                               0};
  scene.meshes.push_back(primitive);

  const auto mesh =
      scene::generateLightmapUvs(scene.meshes, scene.meshData, 0, 128, 2);
  ASSERT_EQ(mesh.indices.size(), indices.size());
  for (size_t i = 0; i < indices.size(); ++i)
    EXPECT_EQ(mesh.vertices[mesh.indices[i]].sourceVertex, indices[i]);

  scene.meshes[0].triMesh.positions.count = 100;
  EXPECT_THROW(scene::generateLightmapUvs(scene.meshes, scene.meshData, 0, 128,
                                          2),
               std::invalid_argument);
}
