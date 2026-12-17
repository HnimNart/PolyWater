#include <gtest/gtest.h>

#include <cstring>

#include "scene/lightmap/lightmap_uv.hpp"
#include "scene/lightmap/lightmap_mesh.hpp"
#include "models/optimizer.hpp"
#include "scene/resources/scene.hpp"

/**********************************************************/
TEST(LightmapMesh, RemapsMaterialAttributesAndBuildsMeshlets)
/**********************************************************/
{
  struct Vertex
  {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
  };
  const std::vector<Vertex> source = {{{0, 0, 0}, {0, 0, 1}, {0, 0}},
                                      {{1, 0, 0}, {0, 0, 1}, {1, 0}},
                                      {{1, 1, 0}, {0, 0, 1}, {1, 1}},
                                      {{0, 1, 0}, {0, 0, 1}, {0, 1}},
                                      {{0, 0, 1}, {0, 1, 0}, {0.5f, 0.5f}}};
  const std::vector<uint32_t> indices = {0, 1, 2, 0, 2, 3, 0, 4, 1};
  scene::Scene scene;
  scene.meshData.emplace_back(sizeof(Vertex) * source.size() +
                              sizeof(uint32_t) * indices.size());
  auto& bytes = scene.meshData[0];
  std::memcpy(bytes.data(), source.data(), sizeof(Vertex) * source.size());
  std::memcpy(bytes.data() + sizeof(Vertex) * source.size(), indices.data(),
              sizeof(uint32_t) * indices.size());
  shaderio::MeshPrimitive primitive{};
  primitive.triMesh.positions = {0, uint32_t(source.size()), sizeof(Vertex)};
  primitive.triMesh.normals = {offsetof(Vertex, normal),
                               uint32_t(source.size()), sizeof(Vertex)};
  primitive.triMesh.texCoords = {offsetof(Vertex, uv), uint32_t(source.size()),
                                 sizeof(Vertex)};
  primitive.triMesh.indices = {uint32_t(sizeof(Vertex) * source.size()),
                               uint32_t(indices.size()), 0};
  primitive.indexType = IndexType32;
  scene.meshes.push_back(primitive);

  const auto uv = scene::generateLightmapUvs(scene.meshes, scene.meshData, 0,
                                             128, 2);
  const auto payload =
      scene::buildLightmapMesh(scene.meshes, scene.meshData, 0, uv);
  ASSERT_EQ(payload.primitives.size(), 1u);
  const auto& mesh = payload.primitives[0];
  EXPECT_GT(mesh.meshlet.meshlets.count, 0u);
  EXPECT_EQ(mesh.triMesh.lightmapUvs.count, uv.vertices.size());
  for (size_t i = 0; i < uv.vertices.size(); ++i)
  {
    const auto& expected = source[uv.vertices[i].sourceVertex];
    auto read = [&](const shaderio::BufferView& view, void* dest, size_t size)
    {
      std::memcpy(dest,
                  payload.rawBuffer.data() + view.offset + i * view.byteStride,
                  size);
    };
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 materialUv;
    glm::vec2 lightmapUv;
    read(mesh.triMesh.positions, &position, sizeof(position));
    read(mesh.triMesh.normals, &normal, sizeof(normal));
    read(mesh.triMesh.texCoords, &materialUv, sizeof(materialUv));
    read(mesh.triMesh.lightmapUvs, &lightmapUv, sizeof(lightmapUv));
    EXPECT_EQ(position, expected.position);
    EXPECT_EQ(normal, expected.normal);
    EXPECT_EQ(materialUv, expected.uv);
    EXPECT_EQ(lightmapUv, uv.vertices[i].uv);
  }
}
