#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

#include "core/math.hpp"
#include "scene/resources/scene.hpp"
#include "scene/resources/scene_resources.hpp"
#include "scene/scene_picker.hpp"
#include "scene_resources_test_access.hpp"

namespace
{

/**********************************************************/
scene::Scene makeTriangleScene()
/**********************************************************/
{
  const glm::vec3 positions[3] = {
      {-1.0f, -1.0f, 0.0f}, {1.0f, -1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
  const uint32_t indices[3] = {0, 1, 2};

  scene::Scene scene;
  std::vector<uint8_t> buffer(sizeof(positions) + sizeof(indices));
  std::memcpy(buffer.data(), positions, sizeof(positions));
  std::memcpy(buffer.data() + sizeof(positions), indices, sizeof(indices));
  scene.meshData.push_back(std::move(buffer));

  shaderio::MeshPrimitive mesh{};
  mesh.triMesh.positions = {0, 3, sizeof(glm::vec3)};
  mesh.triMesh.indices = {sizeof(positions), 3, sizeof(uint32_t)};
  mesh.rawBufferIndex = 0;
  mesh.indexType = IndexType32;
  mesh.bbox.min = glm::vec3(-1.0f, -1.0f, 0.0f);
  mesh.bbox.max = glm::vec3(1.0f, 1.0f, 0.0f);
  scene.meshes.push_back(mesh);

  shaderio::Instance instance{};
  instance.transform = glm::mat4(1.0f);
  instance.meshIndex = 0;
  scene.instances.push_back(instance);
  return scene;
}

class NullDeviceAssets final : public IDeviceAssets
{
public:
  void deinit() override {}
  void beginUploading() override {}
  void endUploading() override {}
  TextureID reserveTextureSlot() override { return 0; }
  bool addAndUploadTexture(const core::Image&, TextureID&, bool) override
  {
    return true;
  }
  uint64_t getTextureHandle(TextureID) override { return 0; }
  bool destroyTexture(TextureID) override { return true; }
  BufferHandle upload(const std::span<const uint8_t>&) override
  {
    return {0x1000, 0};
  }
  void destroyBuffer(BufferID) override {}
  void linkMeshToBuffer(MeshID, BufferID) override {}
  void uploadSceneResoures(const std::vector<shaderio::MeshPrimitive>&,
                           const std::vector<shaderio::Instance>&,
                           const std::vector<shaderio::Material>&) override
  {
  }
  void update(const std::vector<shaderio::MeshPrimitive>&) override {}
  void queueInstances(const std::vector<shaderio::Instance>&) override {}
  void queueMaterials(const std::vector<shaderio::Material>&) override {}
};

constexpr uint32_t kRowLength = 64;

/**********************************************************/
// Triangles in a row along x. Triangle i covers the point (columns[i], 0, 0).
scene::OptimizedPayload makeTriangleRow(const std::vector<uint32_t>& columns)
/**********************************************************/
{
  std::vector<glm::vec3> positions;
  std::vector<uint32_t> indices;
  for (uint32_t column : columns)
  {
    const float x = static_cast<float>(column);
    for (const glm::vec3& position :
         {glm::vec3(x - 0.4f, -0.4f, 0.0f), glm::vec3(x + 0.4f, -0.4f, 0.0f),
          glm::vec3(x, 0.4f, 0.0f)})
    {
      indices.push_back(static_cast<uint32_t>(positions.size()));
      positions.push_back(position);
    }
  }

  const size_t positionBytes = positions.size() * sizeof(glm::vec3);
  const size_t indexBytes = indices.size() * sizeof(uint32_t);
  scene::OptimizedPayload payload{};
  payload.rawBuffer.resize(positionBytes + indexBytes);
  std::memcpy(payload.rawBuffer.data(), positions.data(), positionBytes);
  std::memcpy(payload.rawBuffer.data() + positionBytes, indices.data(),
              indexBytes);

  shaderio::MeshPrimitive mesh{};
  const auto count = static_cast<uint32_t>(indices.size());
  mesh.triMesh.positions = {0, count, sizeof(glm::vec3)};
  mesh.triMesh.indices = {static_cast<uint32_t>(positionBytes), count,
                          sizeof(uint32_t)};
  mesh.triMesh.lightmapUvs.count = count;
  mesh.indexType = IndexType32;
  mesh.bbox.min = glm::vec3(-0.4f, -0.4f, 0.0f);
  mesh.bbox.max = glm::vec3(kRowLength, 0.4f, 0.0f);
  payload.primitives.push_back(mesh);
  return payload;
}

/**********************************************************/
std::optional<scene::RayHit> hitColumn(const scene::InstanceAccelerator& accel,
                                       uint32_t column)
/**********************************************************/
{
  return accel.intersect({static_cast<float>(column), 0.0f, 5.0f},
                         {0.0f, 0.0f, -1.0f});
}

}  // namespace

// -----------------------------------------------------------------------
// InstanceAccelerator
// -----------------------------------------------------------------------

TEST(InstanceAccelerator, picksInstanceAtNewPositionAfterMove)
{
  scene::Scene scene = makeTriangleScene();
  scene::InstanceAccelerator accel;
  accel.build(scene);

  const glm::vec3 forward(0.0f, 0.0f, -1.0f);
  ASSERT_TRUE(accel.intersect({0.0f, 0.0f, 5.0f}, forward));

  scene.instances[0].transform =
      glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f));
  accel.updateInstances();

  EXPECT_FALSE(accel.intersect({0.0f, 0.0f, 5.0f}, forward));
  const auto hit = accel.intersect({10.0f, 0.0f, 5.0f}, forward);
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->instanceID, 0u);
}

TEST(InstanceAccelerator, picksInstanceAddedAfterBuild)
{
  scene::Scene scene = makeTriangleScene();
  scene::InstanceAccelerator accel;
  accel.build(scene);

  shaderio::Instance added = scene.instances[0];
  added.transform =
      glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 10.0f, 0.0f));
  scene.instances.push_back(added);
  accel.updateInstances();

  const auto hit =
      accel.intersect({0.0f, 10.0f, 5.0f}, glm::vec3(0.0f, 0.0f, -1.0f));
  ASSERT_TRUE(hit);
  EXPECT_EQ(hit->instanceID, 1u);
}

TEST(InstanceAccelerator, picksNothingWithoutInstances)
{
  scene::Scene scene = makeTriangleScene();
  const auto instances = std::move(scene.instances);
  scene.instances.clear();
  scene::InstanceAccelerator accel;
  accel.build(scene);

  const glm::vec3 origin(0.0f, 0.0f, 5.0f);
  const glm::vec3 forward(0.0f, 0.0f, -1.0f);
  EXPECT_FALSE(accel.intersect(origin, forward));

  scene.instances = instances;
  accel.updateInstances();
  EXPECT_TRUE(accel.intersect(origin, forward));
}

TEST(InstanceAccelerator, syncFollowsInstalledLightmapMeshes)
{
  std::vector<uint32_t> columns(kRowLength);
  for (uint32_t i = 0; i < kRowLength; ++i)
  {
    columns[i] = i;
  }

  scene::SceneResourcesManager resources;
  resources.init(std::make_shared<NullDeviceAssets>());
  scene::OptimizedPayload original = makeTriangleRow(columns);
  auto& scene = scene::SceneResourcesTestAccess::data(resources);
  scene.meshes = original.primitives;
  scene.meshData = {original.rawBuffer};
  shaderio::Instance instance{};
  instance.transform = glm::mat4(1.0f);
  scene.instances = {instance};
  resources.finalizeSceneResources();

  scene::InstanceAccelerator accel;
  accel.sync(resources);
  for (uint32_t i = 0; i < kRowLength; ++i)
  {
    const auto hit = hitColumn(accel, i);
    ASSERT_TRUE(hit) << i;
    EXPECT_EQ(hit->primitiveIndex, i);
  }

  // Same triangles in another order, as after mesh optimization
  const uint64_t contentRevision = resources.contentRevision();
  std::reverse(columns.begin(), columns.end());
  resources.installLightmapMeshes({{0, makeTriangleRow(columns)}});
  accel.sync(resources);
  for (uint32_t i = 0; i < kRowLength; ++i)
  {
    const auto hit = hitColumn(accel, i);
    ASSERT_TRUE(hit) << i;
    EXPECT_EQ(hit->primitiveIndex, kRowLength - 1 - i);
  }

  // Fewer triangles, as after dropping degenerate ones
  columns.resize(kRowLength / 2);
  resources.installLightmapMeshes({{0, makeTriangleRow(columns)}});
  accel.sync(resources);
  for (uint32_t i = 0; i < kRowLength; ++i)
  {
    EXPECT_EQ(hitColumn(accel, i).has_value(), i >= kRowLength / 2) << i;
  }

  // Lightmap bakes use this revision to notice scene edits
  EXPECT_EQ(resources.contentRevision(), contentRevision);

  instance.translation = glm::vec3(0.0f, 10.0f, 0.0f);
  resources.setInstance(0, instance);
  accel.sync(resources);
  EXPECT_FALSE(hitColumn(accel, kRowLength - 1));
}
