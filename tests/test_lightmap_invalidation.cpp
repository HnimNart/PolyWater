#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <numbers>
#include <random>
#include <thread>

#include "core/math.hpp"
#include "core/path_utils.hpp"
#include "scene/lightmap/lightmap_cache.hpp"
#include "scene/lightmap_controller.hpp"
#include "scene/lightmap_fingerprint.hpp"
#include "scene/resources/scene_resources.hpp"
#include "scene_resources_test_access.hpp"

namespace
{

class TestDeviceAssets final : public IDeviceAssets
{
public:
  void deinit() override {}
  void beginUploading() override { ++begins; }
  void endUploading() override
  {
    ++ends;
    if (failNextUploadEnd)
    {
      failNextUploadEnd = false;
      throw std::runtime_error("Simulated upload completion failure");
    }
  }
  TextureID reserveTextureSlot() override { return nextTexture++; }
  bool addAndUploadTexture(const core::Image&, TextureID&, bool) override
  {
    return true;
  }
  uint64_t getTextureHandle(TextureID) override { return 0; }
  bool destroyTexture(TextureID id) override
  {
    destroyedTextures.push_back(id);
    return true;
  }
  BufferHandle upload(const std::span<const uint8_t>&) override
  {
    return {0x1000, nextBuffer++};
  }
  void destroyBuffer(BufferID id) override { destroyedBuffers.push_back(id); }
  void linkMeshToBuffer(MeshID mesh, BufferID buffer) override
  {
    linkedMesh = mesh;
    linkedBuffer = buffer;
  }
  void uploadSceneResoures(const std::vector<shaderio::MeshPrimitive>&,
                           const std::vector<shaderio::Instance>& instances,
                           const std::vector<shaderio::Material>&) override
  {
    uploadedInstances = instances;
    ++instanceUpdates;
  }
  void update(const std::vector<shaderio::MeshPrimitive>& meshes) override
  {
    uploadedMeshes = meshes;
  }
  void queueInstances(const std::vector<shaderio::Instance>& instances) override
  {
    uploadedInstances = instances;
    ++instanceUpdates;
    if (failNextInstanceUpdate)
    {
      failNextInstanceUpdate = false;
      throw std::runtime_error("Simulated instance upload failure");
    }
  }
  void queueMaterials(const std::vector<shaderio::Material>& materials) override
  {
    uploadedMaterials = materials;
  }

  unsigned begins = 0;
  unsigned ends = 0;
  unsigned instanceUpdates = 0;
  std::vector<shaderio::Instance> uploadedInstances;
  std::vector<shaderio::MeshPrimitive> uploadedMeshes;
  std::vector<shaderio::Material> uploadedMaterials;
  std::vector<TextureID> destroyedTextures;
  std::vector<BufferID> destroyedBuffers;
  TextureID nextTexture = 1;
  BufferID nextBuffer = 0;
  MeshID linkedMesh = 0;
  BufferID linkedBuffer = 0;
  bool failNextInstanceUpdate = false;
  bool failNextUploadEnd = false;
};

// An image file with one pixel
struct TemporaryTexture
{
  std::filesystem::path path =
      std::filesystem::temp_directory_path() /
      ("polywater-texture-" + std::to_string(std::random_device{}()) + ".ppm");

  /**********************************************************/
  TemporaryTexture()
  /**********************************************************/
  {
    std::ofstream(path, std::ios::binary) << "P6 1 1 255\nabc";
  }
  ~TemporaryTexture() { std::filesystem::remove(path); }
};

}  // namespace

/**********************************************************/
TEST(LightmapInvalidation, SkyPowerUpdatesWithSceneAndSkyChanges)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);

  shaderio::SceneInfo info{};
  auto& sky = info.light.skySimpleParam;
  sky.skyColor = sky.horizonColor = sky.groundColor = glm::vec3(1.0f);
  sky.glowIntensity = 0.0f;
  sky.brightness = 2.0f;
  resources.setSceneInfo(info, {});
  constexpr float pi = std::numbers::pi_v<float>;
  EXPECT_NEAR(resources.sceneInfo().light.totalSkyPower, 8.0f * pi, 1e-5f);

  sky.brightness = 0.5f;
  resources.setEnvironment(info.light);
  EXPECT_NEAR(resources.sceneInfo().light.totalSkyPower, 2.0f * pi, 1e-5f);

  scene::SceneResourcesTestAccess::data(resources)
      .sceneInfo.light.skySimpleParam.brightness = 1.0f;
  resources.finalizeSceneResources();
  EXPECT_NEAR(resources.sceneInfo().light.totalSkyPower, 4.0f * pi, 1e-5f);
}

/**********************************************************/
TEST(LightmapInvalidation, SceneEditsPreserveLightmapAssignments)
/**********************************************************/
{
  const TemporaryTexture texture;
  for (int change = 0; change < 5; ++change)
  {
    auto device = std::make_shared<TestDeviceAssets>();
    scene::SceneResourcesManager resources;
    resources.init(device);
    scene::SceneResourcesTestAccess::data(resources).instances.resize(2);
    scene::SceneResourcesTestAccess::data(resources)
        .instances[0]
        .lightmapTextureIndex = 12;
    scene::SceneResourcesTestAccess::data(resources)
        .instances[1]
        .lightmapTextureIndex = 13;

    switch (change)
    {
      case 0:
        resources.loadTexture("texture", texture.path.string());
        break;
      case 1:
        resources.setPunctualLights({});
        break;
      case 2:
        resources.createMaterial({});
        break;
      case 3:
        resources.setInstance(0, resources.getInstances()[0]);
        break;
      case 4:
        resources.finalizeSceneResources();
        break;
    }

    EXPECT_EQ(resources.data().instances[0].lightmapTextureIndex, 12u);
    EXPECT_EQ(resources.data().instances[1].lightmapTextureIndex, 13u);
    if (change >= 3)
    {
      ASSERT_EQ(device->instanceUpdates, 1u);
      ASSERT_EQ(device->uploadedInstances.size(), 2u);
      EXPECT_EQ(device->uploadedInstances[0].lightmapTextureIndex, 12u);
      EXPECT_EQ(device->uploadedInstances[1].lightmapTextureIndex, 13u);
    }
    else
      EXPECT_EQ(device->instanceUpdates, 0u);
    EXPECT_EQ(device->begins, device->ends);
    EXPECT_TRUE(resources.dirty());
  }
}

/**********************************************************/
TEST(LightmapInvalidation, OnlyTheEnvironmentMapWaitsForItsUpload)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  const auto& punctual = resources.sceneInfo().light.punctual;
  const auto revision = resources.contentRevision();

  // Uploaded with the next frame, but it still has to count as a change
  resources.setPunctualLights({{.intensity = 1.0f,
                                .type = shaderio::LightType::ePoint,
                                .color = glm::vec3(1.0f)}});
  EXPECT_EQ(device->begins, 0u);
  EXPECT_EQ(device->ends, 0u);
  EXPECT_TRUE(resources.dirty());
  EXPECT_NE(resources.contentRevision(), revision);
  EXPECT_NEAR(punctual.totalPower, 4.0f * std::numbers::pi_v<float>, 1e-4f);
  EXPECT_EQ(punctual.numLights, 1);
  EXPECT_NE(punctual.lights.address, 0u);

  // Other changes keep the buffer
  const auto buffer = punctual.lightBufferIndex;
  resources.createMaterial({});  // Uploads the area lights
  EXPECT_EQ(device->begins, 0u);
  resources.setEnvironment(resources.sceneInfo().light);
  EXPECT_EQ(device->begins, 1u);
  EXPECT_EQ(device->ends, 1u);
  EXPECT_TRUE(device->destroyedBuffers.empty());

  // Without lights there is no buffer
  resources.removePunctualLight(0);
  EXPECT_EQ(device->destroyedBuffers, std::vector{buffer});
  EXPECT_EQ(punctual.numLights, 0);
  EXPECT_EQ(punctual.lights.address, 0u);
  EXPECT_EQ(punctual.totalPower, 0.0f);
}

/**********************************************************/
TEST(LightmapInvalidation, InstallsPerInstanceTexturesAndReplacesResources)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  scene::SceneResourcesTestAccess::data(resources).meshData.push_back({1});
  scene::SceneResourcesTestAccess::data(resources).meshes.resize(1);
  scene::SceneResourcesTestAccess::data(resources).instances.resize(2);
  scene::SceneResourcesTestAccess::data(resources).instances[0].meshIndex = 0;
  scene::SceneResourcesTestAccess::data(resources).instances[1].meshIndex = 0;
  const auto fingerprint = scene::lightmapFingerprint(resources);

  auto install = [&](uint8_t data = 4)
  {
    scene::LightmapMeshUpload mesh{};
    mesh.meshIndex = 0;
    mesh.payload.rawBuffer = {data, 5, 6};
    mesh.payload.primitives.resize(1);
    mesh.payload.primitives[0].triMesh.lightmapUvs.count = 1;
    core::Image image{};
    image.width = image.height = 1;
    image.format = core::ImageFormat::RGBA32_SFLOAT;
    image.pixels.resize(4 * sizeof(float));
    resources.installLightmapMeshes({mesh});
    resources.installLightmapTextures({{0, image}, {1, image}});
  };
  install();
  ASSERT_EQ(resources.data().meshData.size(), 2u);
  EXPECT_EQ(resources.data().meshes[0].rawBufferIndex, 1u);
  EXPECT_EQ(resources.data().instances[0].lightmapTextureIndex, 1u);
  EXPECT_EQ(resources.data().instances[1].lightmapTextureIndex, 2u);
  EXPECT_EQ(device->linkedBuffer, 0u);
  EXPECT_TRUE(resources.requireRebuild());
  EXPECT_EQ(scene::lightmapFingerprint(resources), fingerprint);

  resources.update(std::make_shared<core::CameraManipulator>());
  install();
  EXPECT_EQ(resources.data().meshData.size(), 2u);
  EXPECT_EQ(resources.data().meshes[0].rawBufferIndex, 1u);
  EXPECT_EQ(resources.data().instances[0].lightmapTextureIndex, 3u);
  EXPECT_EQ(resources.data().instances[1].lightmapTextureIndex, 4u);
  EXPECT_EQ(device->linkedBuffer, 1u);
  EXPECT_EQ(device->destroyedBuffers, std::vector<IDeviceAssets::BufferID>{0});
  EXPECT_TRUE(resources.requireRebuild());
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  EXPECT_EQ(device->destroyedTextures,
            (std::vector<IDeviceAssets::TextureID>{1, 2}));

  resources.update(std::make_shared<core::CameraManipulator>());
  install(7);
  EXPECT_TRUE(resources.requireRebuild());
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  EXPECT_EQ(device->linkedBuffer, 2u);
  EXPECT_EQ(device->destroyedBuffers,
            (std::vector<IDeviceAssets::BufferID>{0, 1}));
}

/**********************************************************/
TEST(LightmapInvalidation, RebuildsOnlyWhenGeometryMayHaveChanged)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  scene::SceneResourcesTestAccess::data(resources).meshes.resize(1);
  scene::SceneResourcesTestAccess::data(resources).instances.resize(1);
  scene::LightmapMeshUpload mesh{};
  mesh.payload.rawBuffer.resize(61);
  mesh.payload.rawBuffer[48] = 0;
  mesh.payload.rawBuffer[52] = 1;
  mesh.payload.rawBuffer[56] = 2;
  mesh.payload.primitives.resize(1);
  auto& primitive = mesh.payload.primitives[0];
  primitive.indexType = 1;
  primitive.triMesh.positions = {0, 3, 16};
  primitive.triMesh.indices = {48, 3, 4};
  primitive.triMesh.lightmapUvs.count = 1;
  scene::SceneResourcesTestAccess::data(resources).meshData.push_back(
      mesh.payload.rawBuffer);
  scene::SceneResourcesTestAccess::data(resources).meshes[0] = primitive;

  core::Image image{};
  image.width = image.height = 1;
  image.format = core::ImageFormat::RGBA32_SFLOAT;
  image.pixels.resize(16);
  const auto camera = std::make_shared<core::CameraManipulator>();
  auto install = [&]
  {
    resources.installLightmapMeshes({mesh});
    resources.installLightmapTextures({{0, image}});
  };

  install();
  EXPECT_FALSE(resources.requireRebuild());
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  resources.update(camera);

  mesh.payload.rawBuffer[60] = 1;
  install();
  EXPECT_FALSE(resources.requireRebuild());
  resources.update(camera);

  // Interleaved attributes are included in the fast comparison.
  mesh.payload.rawBuffer[12] = 1;
  install();
  EXPECT_TRUE(resources.requireRebuild());
  resources.update(camera);

  mesh.payload.rawBuffer[52] = 2;
  install();
  EXPECT_TRUE(resources.requireRebuild());
  resources.update(camera);

  mesh.payload.rawBuffer[0] = 1;
  install();
  EXPECT_TRUE(resources.requireRebuild());
  resources.update(camera);

  mesh.payload.primitives[0].triMesh.positions.byteStride = 12;
  install();
  EXPECT_TRUE(resources.requireRebuild());
  resources.update(camera);

  mesh.payload.primitives[0].triMesh.indices.offset = 100;
  install();
  EXPECT_TRUE(resources.requireRebuild());
}

TEST(LightmapInvalidation, OnlyInstanceChangesRequireAccelerationUpdate)
{
  const TemporaryTexture texture;
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  auto camera = std::make_shared<core::CameraManipulator>();

  resources.addInstance(shaderio::Instance{});
  resources.setPunctualLights({});
  EXPECT_TRUE(resources.dirty());
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  resources.update(camera);

  const MaterialID material = resources.createMaterial({});
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  resources.update(camera);

  // Except for turning cutout on or off
  resources.setMaterial(material, {.alphaCutoff = 0.5f});
  EXPECT_TRUE(resources.requireAccelerationUpdate());
  resources.update(camera);
  resources.setMaterial(material, {.alphaCutoff = 0.6f});
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  resources.update(camera);

  resources.loadTexture("texture", texture.path.string());
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  resources.update(camera);

  resources.setInstance(0, resources.getInstances()[0]);
  EXPECT_TRUE(resources.requireAccelerationUpdate());
  resources.update(camera);
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  resources.setDirty(true);
  EXPECT_TRUE(resources.requireAccelerationUpdate());
}

/**********************************************************/
TEST(LightmapInvalidation, AddingToLoadedSceneNeedsNoRebuildOrWait)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  scene::SceneResourcesTestAccess::data(resources).meshes.resize(1);
  resources.finalizeSceneResources();
  resources.update(std::make_shared<core::CameraManipulator>());
  const unsigned begins = device->begins;

  resources.createMaterial(shaderio::Material{});
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  resources.createInstance(0);

  EXPECT_TRUE(resources.requireAccelerationUpdate());
  EXPECT_FALSE(resources.requireRebuild());
  EXPECT_EQ(device->uploadedInstances.size(), 1u);
  EXPECT_EQ(device->uploadedMaterials.size(), 1u);
  EXPECT_EQ(device->begins, begins);
}

/**********************************************************/
TEST(SceneResources, SetInstanceStoresItWithItsMatrices)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  resources.addInstance(shaderio::Instance{});
  resources.addInstance(shaderio::Instance{});
  const auto revision = resources.contentRevision();
  EXPECT_FALSE(resources.dirty());

  shaderio::Instance instance = resources.getInstances()[1];
  instance.translation = glm::vec3(1.0f, 2.0f, 3.0f);
  instance.scale = glm::vec3(2.0f);
  instance.lightmapTextureIndex = 5;
  resources.setInstance(1, instance);

  const auto& stored = resources.getInstances()[1];
  EXPECT_EQ(stored.translation, instance.translation);
  EXPECT_EQ(stored.lightmapTextureIndex, 5u);
  EXPECT_EQ(stored.transform,
            core::composeTransform(instance.translation, instance.rotation,
                                   instance.scale));
  EXPECT_EQ(stored.normalMatrix, core::computeNormalMatrix(stored.transform));
  EXPECT_EQ(resources.getInstances()[0].translation, glm::vec3(0.0f));

  EXPECT_EQ(resources.contentRevision(), revision + 1);
  EXPECT_TRUE(resources.dirty());
  EXPECT_TRUE(resources.requireAccelerationUpdate());
  EXPECT_FALSE(resources.requireRebuild());
  EXPECT_EQ(device->instanceUpdates, 1u);
  ASSERT_EQ(device->uploadedInstances.size(), 2u);
  EXPECT_EQ(device->uploadedInstances[1].transform, stored.transform);
  EXPECT_EQ(device->begins, 0u);
}

/**********************************************************/
TEST(SceneResources, MaterialEditsQueueTheMaterials)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  auto revision = resources.contentRevision();

  const MaterialID id = resources.createMaterial({.roughnessFactor = 0.25f});
  EXPECT_EQ(resources.contentRevision(), ++revision);
  ASSERT_EQ(device->uploadedMaterials.size(), 1u);

  shaderio::Material material = resources.getMaterials()[id];
  material.roughnessFactor = 0.75f;
  resources.setMaterial(id, material);
  EXPECT_EQ(resources.getMaterials()[id].roughnessFactor, 0.75f);
  EXPECT_EQ(device->uploadedMaterials[0].roughnessFactor, 0.75f);
  EXPECT_EQ(resources.contentRevision(), ++revision);
  EXPECT_TRUE(resources.dirty());
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  EXPECT_EQ(device->instanceUpdates, 0u);
  EXPECT_EQ(device->begins, 0u);
}

/**********************************************************/
TEST(SceneResources, PunctualLightEditsUploadTheLights)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  auto revision = resources.contentRevision();
  const auto& punctual = resources.sceneInfo().light.punctual;

  resources.setPunctualLights({{.intensity = 1.0f}, {.intensity = 2.0f}});
  EXPECT_EQ(resources.contentRevision(), ++revision);
  EXPECT_EQ(punctual.numLights, 2);

  resources.setPunctualLight(1, {.intensity = 3.0f});
  EXPECT_EQ(resources.contentRevision(), ++revision);
  EXPECT_EQ(resources.getPunctualLights()[0].intensity, 1.0f);
  EXPECT_EQ(resources.getPunctualLights()[1].intensity, 3.0f);

  resources.removePunctualLight(0);
  EXPECT_EQ(resources.contentRevision(), ++revision);
  ASSERT_EQ(resources.getPunctualLights().size(), 1u);
  EXPECT_EQ(resources.getPunctualLights()[0].intensity, 3.0f);
  EXPECT_EQ(punctual.numLights, 1);
  EXPECT_TRUE(resources.dirty());
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  EXPECT_EQ(device->begins, 0u);
}

/**********************************************************/
TEST(SceneResources, SetEnvironmentLeavesTheOtherLightsAlone)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  shaderio::Light environment = resources.sceneInfo().light;
  resources.setPunctualLights({{.intensity = 1.0f}});
  const auto revision = resources.contentRevision();

  environment.useSky = true;
  environment.backgroundColor = glm::vec3(0.1f, 0.2f, 0.3f);
  environment.skySimpleParam.brightness = 0.5f;
  environment.envmapLight.scale = 2.0f;
  resources.setEnvironment(environment);  // Copied before the light was added

  const shaderio::Light& stored = resources.sceneInfo().light;
  EXPECT_TRUE(stored.useSky);
  EXPECT_EQ(stored.backgroundColor, environment.backgroundColor);
  EXPECT_EQ(stored.skySimpleParam.brightness, 0.5f);
  EXPECT_EQ(stored.envmapLight.scale, 2.0f);
  EXPECT_EQ(stored.punctual.numLights, 1);
  EXPECT_EQ(resources.contentRevision(), revision + 1);
  EXPECT_TRUE(resources.dirty());
  EXPECT_FALSE(resources.requireAccelerationUpdate());
  EXPECT_EQ(device->begins, 1u);
  EXPECT_EQ(device->ends, 1u);
}

/**********************************************************/
TEST(SceneResources, LoadingUploadsNothingBeforeItIsFinalized)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  resources.addInstance(shaderio::Instance{});
  resources.clearInstances();
  resources.addMaterial(shaderio::Material{});
  resources.addInstance(shaderio::Instance{});
  resources.setSceneInfo(resources.sceneInfo(), {{.intensity = 1.0f}});

  EXPECT_FALSE(resources.dirty());
  EXPECT_EQ(device->instanceUpdates, 0u);
  EXPECT_EQ(device->nextBuffer, 0u);
  EXPECT_EQ(resources.sceneInfo().light.punctual.numLights, 0);

  resources.finalizeSceneResources();
  EXPECT_EQ(device->instanceUpdates, 1u);
  EXPECT_EQ(device->uploadedInstances.size(), 1u);
  EXPECT_EQ(resources.sceneInfo().light.punctual.numLights, 1);
}

/**********************************************************/
TEST(LightmapInvalidation, PendingSceneRebuildSurvivesLightmapInstall)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  scene::SceneResourcesTestAccess::data(resources).meshes.resize(1);
  resources.addInstance(shaderio::Instance{});
  resources.finalizeSceneResources();
  scene::LightmapMeshUpload mesh{};
  mesh.payload.rawBuffer = {1};
  mesh.payload.primitives.resize(1);
  mesh.payload.primitives[0].triMesh.lightmapUvs.count = 1;
  core::Image image{};
  image.width = image.height = 1;
  image.format = core::ImageFormat::RGBA32_SFLOAT;
  image.pixels.resize(16);
  ASSERT_TRUE(resources.requireRebuild());
  resources.installLightmapMeshes({mesh});
  resources.installLightmapTextures({{0, image}});
  EXPECT_TRUE(resources.requireRebuild());
}

/**********************************************************/
TEST(LightmapInvalidation, RestoresOriginalInstancesWhenTextureUploadFails)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  scene::SceneResourcesTestAccess::data(resources).meshData.push_back({1});
  scene::SceneResourcesTestAccess::data(resources).meshes.resize(1);
  scene::SceneResourcesTestAccess::data(resources).instances.resize(1);
  scene::SceneResourcesTestAccess::data(resources).instances[0].meshIndex = 0;
  scene::SceneResourcesTestAccess::data(resources)
      .instances[0]
      .lightmapTextureIndex = 42;
  scene::LightmapMeshUpload mesh{};
  mesh.payload.rawBuffer = {4};
  mesh.payload.primitives.resize(1);
  mesh.payload.primitives[0].triMesh.lightmapUvs.count = 1;
  core::Image image{};
  image.width = image.height = 1;
  image.format = core::ImageFormat::RGBA32_SFLOAT;
  image.pixels.resize(16);
  resources.installLightmapMeshes({mesh});
  device->failNextInstanceUpdate = true;
  EXPECT_THROW(resources.installLightmapTextures({{0, image}}),
               std::runtime_error);
  ASSERT_EQ(device->uploadedInstances.size(), 1u);
  EXPECT_EQ(device->uploadedInstances[0].lightmapTextureIndex, 42u);
  EXPECT_EQ(resources.data().instances[0].lightmapTextureIndex, 42u);
  EXPECT_EQ(device->uploadedMeshes[0].triMesh.lightmapUvs.count, 1u);
  EXPECT_EQ(resources.data().meshData.size(), 2u);
  EXPECT_EQ(device->begins, device->ends);
  EXPECT_EQ(device->destroyedTextures,
            (std::vector<IDeviceAssets::TextureID>{1}));
  EXPECT_TRUE(device->destroyedBuffers.empty());
}

/**********************************************************/
TEST(LightmapInvalidation, DoesNotRepeatFailedUploadCompletion)
/**********************************************************/
{
  auto device = std::make_shared<TestDeviceAssets>();
  scene::SceneResourcesManager resources;
  resources.init(device);
  scene::SceneResourcesTestAccess::data(resources).meshes.resize(1);
  scene::SceneResourcesTestAccess::data(resources).instances.resize(1);
  scene::LightmapMeshUpload mesh{};
  mesh.payload.rawBuffer = {4};
  mesh.payload.primitives.resize(1);
  mesh.payload.primitives[0].triMesh.lightmapUvs.count = 1;
  core::Image image{};
  image.width = image.height = 1;
  image.format = core::ImageFormat::RGBA32_SFLOAT;
  image.pixels.resize(16);
  device->failNextUploadEnd = true;

  EXPECT_THROW(resources.installLightmapMeshes({mesh}), std::runtime_error);
  EXPECT_EQ(device->ends, 1u);
  EXPECT_EQ(resources.data().instances[0].lightmapTextureIndex, 0u);
}

/**********************************************************/
TEST(LightmapController, GeneratesBakesAndRestoresAcrossScenes)
/**********************************************************/
{
  const std::string name =
      "polywater-controller-" + std::to_string(std::random_device{}());
  const auto modelPath =
      std::filesystem::temp_directory_path() / (name + ".obj");
  const auto scenePath =
      std::filesystem::temp_directory_path() / (name + ".json");
  uint64_t hash = 14695981039346656037ULL;
  for (unsigned char c :
       std::filesystem::absolute(scenePath).lexically_normal().generic_string())
    hash = (hash ^ c) * 1099511628211ULL;
  const auto cacheName = fmt::format("{:016x}", hash);
  const auto lightmapPath = std::filesystem::path(ROOT_DIR) /
                            ".cache/lightmaps" / (cacheName + ".lightmap");
  const auto uvPath = std::filesystem::path(ROOT_DIR) / ".cache/lightmaps" /
                      (cacheName + ".uvmap");
  const auto modelCache = core::getCacheDir() / (name + "_obj_p0.meshcache");
  struct Cleanup
  {
    std::vector<std::filesystem::path> paths;
    /**********************************************************/
    ~Cleanup()
    /**********************************************************/
    {
      for (const auto& path : paths)
      {
        std::error_code error;
        std::filesystem::remove(path, error);
      }
    }
  } cleanup{{modelPath, lightmapPath, uvPath, modelCache}};

  {
    std::ofstream model(modelPath);
    model << "o receiver\nv 0 0 0\nv 1 0 0\nv 0 1 0\n"
             "vn 0 0 1\nf 1//1 2//1 3//1\n";
    ASSERT_TRUE(model.good());
  }
  auto makeResources = [&]()
  {
    auto resources = std::make_unique<scene::SceneResourcesManager>();
    resources->init(std::make_shared<TestDeviceAssets>());
    resources->addMaterial(shaderio::Material{}, "default");
    resources->loadModel(modelPath.string(), name);
    resources->finalizeSceneResources();
    return resources;
  };
  int bakedTiles = 0;
  std::vector<float> bakedMaxIrradiance;
  std::vector<bool> bakedMis;
  std::vector<std::pair<uint32_t, uint32_t>> bakedRows;
  const shaderio::SceneInfo* expectedSceneInfo = nullptr;
  bool invalidTile = true;
  bool noisyBake = false;
  scene::LightmapController::Backend backend{
      [] { return size_t(16); }, [] {},
      [&](const scene::LightmapBakeParams& params)
      {
        const auto& [sceneInfo, width, height, surface, samples, bounces,
                     padding, firstRow, maxIrradiance, misEnabled] = params;
        ++bakedTiles;
        EXPECT_EQ(&sceneInfo, expectedSceneInfo);
        EXPECT_EQ(samples, 1);
        EXPECT_EQ(bounces, 4);
        EXPECT_EQ(padding, 0u);
        bakedMaxIrradiance.push_back(maxIrradiance);
        bakedMis.push_back(misEnabled);
        bakedRows.emplace_back(firstRow, height);
        EXPECT_EQ(surface.size(), size_t(width) * height);
        if (invalidTile)
          return std::vector<glm::vec4>{};
        if (noisyBake)
        {
          std::vector<glm::vec4> result(surface.size(), glm::vec4(0));
          for (size_t i = 0; i < surface.size(); ++i)
            if (surface[i].covered)
              result[i] = glm::vec4(
                  ((i % width + i / width + firstRow) % 2) ? 8.0f : 12.0f, 0, 0,
                  1);
          return result;
        }
        return std::vector<glm::vec4>(surface.size(), glm::vec4(0.25f));
      }};
  auto resources = makeResources();
  expectedSceneInfo = &resources->sceneInfo();
  scene::LightmapController controller(*resources, backend);
  EXPECT_FALSE(controller.settings().denoise);
  EXPECT_TRUE(controller.settings().misEnabled);
  EXPECT_FALSE(controller.bakedUvsCurrent());
  controller.settings().resolution = 32;
  controller.settings().samples = 1;
  controller.settings().maxIrradiance = 6.5f;
  controller.load(scenePath);
  controller.requestUvs();
  controller.update();
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (controller.active() && std::chrono::steady_clock::now() < deadline)
  {
    controller.update();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  ASSERT_FALSE(controller.active());
  ASSERT_NE(controller.preparedUvs(), nullptr) << controller.status();
  EXPECT_TRUE(controller.uvsCurrent());
  EXPECT_TRUE(std::filesystem::exists(uvPath));
  EXPECT_FALSE(std::filesystem::exists(lightmapPath));

  auto uvOnlyResources = makeResources();
  scene::LightmapController uvOnly(*uvOnlyResources, backend);
  uvOnly.load(scenePath);
  ASSERT_NE(uvOnly.preparedUvs(), nullptr) << uvOnly.status();
  EXPECT_TRUE(uvOnly.uvsCurrent());
  EXPECT_EQ(uvOnlyResources->data().instances[0].lightmapTextureIndex, 0u);

  controller.requestBake();
  controller.update();
  ASSERT_FALSE(controller.active());
  EXPECT_NE(controller.status().find("invalid tile size"), std::string::npos);
  EXPECT_FALSE(std::filesystem::exists(lightmapPath));
  invalidTile = false;

  controller.settings().rowsPerStep = 0;
  controller.requestBake();
  controller.update();
  ASSERT_FALSE(controller.active());
  EXPECT_NE(controller.status().find("rows per step"), std::string::npos);
  EXPECT_FALSE(controller.bakeTiming());
  controller.settings().rowsPerStep = 8193;
  controller.requestBake();
  controller.update();
  ASSERT_FALSE(controller.active());
  EXPECT_NE(controller.status().find("rows per step"), std::string::npos);

  controller.settings().rowsPerStep = 1;
  bakedRows.clear();
  controller.requestBake();
  controller.update();
  ASSERT_TRUE(controller.active());
  ASSERT_TRUE(controller.bakeTiming());
  EXPECT_TRUE(controller.bakeTiming()->running);
  controller.cancel();
  controller.update();
  ASSERT_FALSE(controller.active());
  ASSERT_TRUE(controller.bakeTiming());
  EXPECT_FALSE(controller.bakeTiming()->running);
  EXPECT_EQ(controller.status(), "Bake cancelled");

  controller.settings().rowsPerStep = 7;
  controller.settings().misEnabled = false;
  bakedRows.clear();
  bakedMis.clear();
  controller.requestBake();
  controller.update();
  ASSERT_TRUE(controller.active());
  controller.settings().rowsPerStep = 1;
  controller.settings().misEnabled = true;
  while (controller.active() && std::chrono::steady_clock::now() < deadline)
    controller.update();
  ASSERT_FALSE(controller.active());
  ASSERT_TRUE(controller.bakeTiming());
  EXPECT_FALSE(controller.bakeTiming()->running);
  EXPECT_EQ(controller.bakeTiming()->steps, bakedRows.size());
  EXPECT_GE(controller.bakeTiming()->elapsedSeconds, 0.0);
  EXPECT_GE(controller.bakeTiming()->backendSeconds, 0.0);
  ASSERT_GT(bakedRows.size(), 1u);
  for (const auto& [firstRow, height] : bakedRows)
  {
    EXPECT_EQ(firstRow % 7, 0u);
    EXPECT_GE(height, 1u);
    EXPECT_LE(height, 7u);
  }
  ASSERT_FALSE(bakedMis.empty());
  EXPECT_TRUE(std::none_of(bakedMis.begin(), bakedMis.end(),
                           [](bool enabled) { return enabled; }));
  EXPECT_TRUE(controller.bakeStale());
  controller.settings().misEnabled = false;
  controller.settings().rowsPerStep = 32;
  EXPECT_GT(bakedTiles, 0);
  ASSERT_FALSE(bakedMaxIrradiance.empty());
  EXPECT_TRUE(std::all_of(bakedMaxIrradiance.begin(), bakedMaxIrradiance.end(),
                          [](float value) { return value == 6.5f; }));
  EXPECT_TRUE(std::filesystem::exists(lightmapPath)) << controller.status();
  EXPECT_GT(resources->data().instances[0].lightmapTextureIndex, 0u);
  EXPECT_FALSE(controller.bakeStale());
  EXPECT_TRUE(controller.bakedUvsCurrent());

  auto reloaded = makeResources();
  scene::LightmapController restored(*reloaded, backend);
  restored.load(scenePath);
  ASSERT_NE(restored.preparedUvs(), nullptr) << restored.status();
  EXPECT_TRUE(restored.uvsCurrent());
  EXPECT_TRUE(restored.bakedUvsCurrent());
  EXPECT_FLOAT_EQ(restored.settings().maxIrradiance, 6.5f);
  EXPECT_FALSE(restored.settings().misEnabled);
  EXPECT_GT(reloaded->data().instances[0].lightmapTextureIndex, 0u);

  auto legacyCache = scene::loadLightmapCache(
      lightmapPath, scene::lightmapFingerprint(*resources));
  ASSERT_TRUE(legacyCache);
  legacyCache->misEnabled.reset();
  scene::saveLightmapCache(lightmapPath, *legacyCache);
  auto legacyResources = makeResources();
  scene::LightmapController legacy(*legacyResources, backend);
  legacy.load(scenePath);
  EXPECT_TRUE(legacy.settings().misEnabled);
  EXPECT_FALSE(legacy.bakeStale());
  EXPECT_GT(legacyResources->data().instances[0].lightmapTextureIndex, 0u);

  const auto bakedTexture = resources->data().instances[0].lightmapTextureIndex;
  resources->setPunctualLights(resources->getPunctualLights());
  EXPECT_TRUE(controller.bakeStale());
  controller.update();
  EXPECT_EQ(resources->data().instances[0].lightmapTextureIndex, bakedTexture);
  EXPECT_TRUE(controller.bakeStale());

  invalidTile = true;
  controller.requestBake();
  controller.update();
  ASSERT_FALSE(controller.active());
  EXPECT_TRUE(controller.bakeStale());
  EXPECT_EQ(resources->data().instances[0].lightmapTextureIndex, bakedTexture);

  invalidTile = false;
  noisyBake = true;
  controller.settings().misEnabled = true;
  bakedMis.clear();
  controller.settings().denoise = true;
  controller.settings().denoiseStrength = 1.0f;
  const auto instance = resources->data().instances[0];
  const auto& mesh = controller.preparedUvs()->meshes.at(instance.meshIndex);
  const auto surface =
      scene::generateLightmapSurface(mesh.uv, mesh.geometry.positions,
                                     mesh.geometry.normals, instance.transform);
  std::vector<glm::vec4> expected(surface.samples.size(), glm::vec4(0));
  for (size_t i = 0; i < expected.size(); ++i)
    if (surface.samples[i].covered)
      expected[i] = glm::vec4(
          ((i % mesh.uv.width + i / mesh.uv.width) % 2) ? 8.0f : 12.0f, 0, 0,
          1);
  const auto unfiltered = expected;
  scene::denoiseLightmap(mesh.uv.width, mesh.uv.height, surface.samples,
                         expected, 1.0f);
  EXPECT_NE(expected, unfiltered);
  scene::dilateLightmap(mesh.uv.width, mesh.uv.height, surface.samples,
                        expected, controller.preparedUvs()->padding);
  resources->update(std::make_shared<core::CameraManipulator>());
  controller.requestBake();
  controller.update();
  const auto rebakeDeadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (controller.active() &&
         std::chrono::steady_clock::now() < rebakeDeadline)
    controller.update();
  ASSERT_FALSE(controller.active());
  ASSERT_FALSE(bakedMis.empty());
  EXPECT_TRUE(std::all_of(bakedMis.begin(), bakedMis.end(),
                          [](bool enabled) { return enabled; }));
  EXPECT_FALSE(controller.bakeStale());
  EXPECT_FALSE(resources->requireRebuild());
  EXPECT_NE(resources->data().instances[0].lightmapTextureIndex, bakedTexture);
  const auto cache = scene::loadLightmapCache(
      lightmapPath, scene::lightmapFingerprint(*resources));
  ASSERT_TRUE(cache);
  ASSERT_TRUE(cache->misEnabled.has_value());
  EXPECT_TRUE(*cache->misEnabled);
  ASSERT_EQ(cache->instances.size(), 1u);
  ASSERT_EQ(cache->instances[0].image.pixels.size(),
            expected.size() * sizeof(glm::vec4));
  std::vector<glm::vec4> actual(expected.size());
  std::memcpy(actual.data(), cache->instances[0].image.pixels.data(),
              cache->instances[0].image.pixels.size());
  EXPECT_EQ(actual, expected);

  auto alteredUvs = scene::loadLightmapUvCache(
      uvPath, scene::lightmapUvFingerprint(*resources));
  ASSERT_TRUE(alteredUvs);
  ASSERT_FALSE(alteredUvs->meshes.empty());
  ASSERT_FALSE(alteredUvs->meshes[0].uv.vertices.empty());
  auto& coordinate = alteredUvs->meshes[0].uv.vertices[0].uv.x;
  coordinate += coordinate < 0.5f ? 0.001f : -0.001f;
  scene::saveLightmapUvCache(uvPath, *alteredUvs);
  auto alteredResources = makeResources();
  scene::LightmapController altered(*alteredResources, backend);
  altered.load(scenePath);
  ASSERT_NE(altered.preparedUvs(), nullptr);
  EXPECT_EQ(altered.preparedUvs()->resolution, cache->resolution);
  EXPECT_FALSE(altered.bakedUvsCurrent());

  controller.settings().resolution = 64;
  controller.requestUvs();
  controller.update();
  const auto uvDeadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (controller.active() && std::chrono::steady_clock::now() < uvDeadline)
  {
    controller.update();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  ASSERT_FALSE(controller.active());
  ASSERT_EQ(controller.preparedUvs()->resolution, 64) << controller.status();
  EXPECT_FALSE(controller.bakedUvsCurrent());

  auto mismatchedResources = makeResources();
  scene::LightmapController mismatched(*mismatchedResources, backend);
  mismatched.load(scenePath);
  ASSERT_NE(mismatched.preparedUvs(), nullptr);
  EXPECT_EQ(mismatched.preparedUvs()->resolution, 64);
  EXPECT_TRUE(mismatched.uvsCurrent());
  EXPECT_FALSE(mismatched.bakedUvsCurrent());
}
