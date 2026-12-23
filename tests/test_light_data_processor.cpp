#include <gtest/gtest.h>

#include <cstring>
#include <numbers>

#include "lights/light_data_processor.hpp"
#include "shaders/include/core/cdf.h.slang"
#include "shaders/include/light/mis.h.slang"

using glm::clamp;
using glm::max;
using glm::min;
using shaderio::AreaLight;
using shaderio::EnvmapLight;
using shaderio::float3;
using shaderio::float4;
using shaderio::Light;
using shaderio::SceneInfo;
using shaderio::SkySimpleParameters;
#define __init LightStrategySampler
#include "shaders/include/light/light_strategy.h.slang"
#undef __init

namespace
{
class CapturingAssets : public IDeviceAssets
{
public:
  std::vector<std::vector<uint8_t>> buffers;

  void deinit() override {}
  void beginUploading() override {}
  void endUploading() override {}
  unsigned int reserveTextureSlot() override { return 0; }
  bool addAndUploadTexture(const core::Image&, TextureID&, bool) override
  {
    return false;
  }
  uint64_t getTextureHandle(TextureID) override { return 0; }
  bool destroyTexture(TextureID) override { return false; }
  BufferHandle upload(const std::span<const uint8_t>& data) override
  {
    buffers.emplace_back(data.begin(), data.end());
    return {uint64_t(buffers.size()), uint32_t(buffers.size() - 1)};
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
}  // namespace

TEST(LightDataProcessor, MisWeightsCoverUnequalAndMissingStrategies)
{
  EXPECT_FLOAT_EQ(misWeight(1.0f, 1.0f), 0.5f);
  EXPECT_NEAR(misWeight(2.0f, 1.0f), 0.8f, 1e-6f);
  EXPECT_NEAR(misWeight(1.0f, 2.0f), 0.2f, 1e-6f);
  EXPECT_FLOAT_EQ(misWeight(1.0f, 0.0f), 1.0f);
  EXPECT_FLOAT_EQ(misWeight(0.0f, 1.0f), 0.0f);
  EXPECT_FLOAT_EQ(misWeight(0.0f, 0.0f), 0.0f);
}

TEST(LightDataProcessor, DisablingMisKeepsOnlySampledDirectLight)
{
  EXPECT_NEAR(bsdfDirectLightWeight(1.0f, 2.0f, true), 0.2f, 1e-6f);
  EXPECT_FLOAT_EQ(bsdfDirectLightWeight(1.0f, 2.0f, false), 0.0f);
  EXPECT_FLOAT_EQ(bsdfDirectLightWeight(1.0f, 0.0f, false), 1.0f);
  EXPECT_FLOAT_EQ(bsdfDirectLightWeight(0.0f, 2.0f, false), 1.0f);
}

TEST(LightDataProcessor, LightSampleMisRespectsProbabilityMeasure)
{
  EXPECT_FLOAT_EQ(lightSampleMisWeight(0.25f, 1.0f, true, true), 1.0f);
  EXPECT_NEAR(lightSampleMisWeight(0.25f, 1.0f, false, true), 1.0f / 17.0f,
              1e-6f);
  EXPECT_FLOAT_EQ(lightSampleMisWeight(0.25f, 1.0f, false, false), 1.0f);
  EXPECT_FLOAT_EQ(lightSampleMisWeight(0.25f, 0.0f, false, true), 1.0f);
}

TEST(LightDataProcessor, DirectLightingStrategiesHaveComplementaryWeights)
{
  const float lightPdf = 0.25f * 2.0f;
  const float bsdfPdf = 1.0f;
  EXPECT_NEAR(lightSampleMisWeight(lightPdf, bsdfPdf, false, true) +
                  bsdfDirectLightWeight(bsdfPdf, lightPdf, true),
              1.0f, 1e-6f);
  EXPECT_FLOAT_EQ(lightSampleMisWeight(lightPdf, bsdfPdf, false, false), 1.0f);
  EXPECT_FLOAT_EQ(bsdfDirectLightWeight(bsdfPdf, lightPdf, false), 0.0f);
  EXPECT_FLOAT_EQ(bsdfDirectLightWeight(bsdfPdf, 0.0f, false), 1.0f);
}

TEST(LightDataProcessor, LightStrategyProbabilitiesMatchAvailableLights)
{
  SceneInfo scene{};
  scene.light.totalSkyPower =
      scene::LightDataProcessor::computeSkyLightContribution(
          scene.light.skySimpleParam);
  LightStrategySampler sampler(scene.light);
  auto probabilities = sampler.probabilities;
  EXPECT_TRUE(sampler.empty());
  EXPECT_FLOAT_EQ(probabilities.analytical, 0.0f);
  EXPECT_FLOAT_EQ(probabilities.area, 0.0f);
  EXPECT_FLOAT_EQ(probabilities.environment, 0.0f);
  EXPECT_FLOAT_EQ(probabilities.sky, 0.0f);

  scene.light.punctual.numLights = 2;
  scene.light.punctual.totalPower = 4.0f;
  scene.light.areaLight.nTriangles = 1;
  scene.light.areaLight.totalSum = 2.0f;
  scene.light.useEnv = 1;
  scene.light.envmapLight.scale = 1.0f;
  scene.light.envmapLight.totalSum = 6.0f;
  scene.light.useSky = 1;
  sampler = LightStrategySampler(scene.light);
  probabilities = sampler.probabilities;
  EXPECT_NEAR(probabilities.analytical, 1.0f / 3.0f, 1e-6f);
  EXPECT_NEAR(probabilities.area, 1.0f / 6.0f, 1e-6f);
  EXPECT_NEAR(probabilities.environment, 0.5f, 1e-6f);
  EXPECT_FLOAT_EQ(probabilities.sky, 0.0f);

  scene.light.useEnv = 0;
  sampler = LightStrategySampler(scene.light);
  probabilities = sampler.probabilities;
  EXPECT_FLOAT_EQ(probabilities.environment, 0.0f);
  EXPECT_GT(probabilities.sky, 0.0f);
  EXPECT_NEAR(probabilities.analytical + probabilities.area + probabilities.sky,
              1.0f, 1e-6f);
}

TEST(LightDataProcessor, LightStrategySamplerSelectsAvailableCategories)
{
  SceneInfo scene{};
  scene.light.totalSkyPower =
      scene::LightDataProcessor::computeSkyLightContribution(
          scene.light.skySimpleParam);
  LightStrategySampler empty(scene.light);
  EXPECT_EQ(empty.sample(0.0f).strategy, LightStrategy::eNone);
  EXPECT_FLOAT_EQ(empty.sample(0.0f).pdf, 0.0f);

  scene.light.punctual.numLights = 1;
  scene.light.punctual.totalPower = 2.0f;
  scene.light.areaLight.nTriangles = 1;
  scene.light.areaLight.totalSum = 1.0f;
  scene.light.useEnv = 1;
  scene.light.envmapLight.scale = 1.0f;
  scene.light.envmapLight.totalSum = 1.0f;
  LightStrategySampler sampler(scene.light);
  EXPECT_FALSE(sampler.empty());
  for (const auto& test : {std::pair{0.0f, LightStrategy::eAnalytical},
                           std::pair{0.499f, LightStrategy::eAnalytical},
                           std::pair{0.5f, LightStrategy::eArea},
                           std::pair{0.75f, LightStrategy::eEnvironment},
                           std::pair{0.999f, LightStrategy::eEnvironment}})
  {
    auto selection = sampler.sample(test.first);
    EXPECT_EQ(selection.strategy, test.second);
    EXPECT_FLOAT_EQ(selection.pdf, sampler.pdf(test.second));
  }
  EXPECT_FLOAT_EQ(sampler.pdf(LightStrategy::eSky), 0.0f);

  scene.light.punctual.numLights = 0;
  scene.light.areaLight.nTriangles = 0;
  scene.light.useEnv = 0;
  scene.light.useSky = 1;
  sampler = LightStrategySampler(scene.light);
  auto sky = sampler.sample(0.0f);
  EXPECT_EQ(sky.strategy, LightStrategy::eSky);
  EXPECT_FLOAT_EQ(sky.pdf, 1.0f);
}

TEST(LightDataProcessor, SkyPowerIncludesBackgroundAndSun)
{
  shaderio::SkySimpleParameters sky{};
  sky.skyColor = {0.5f, 0.0f, 0.0f};
  sky.horizonColor = {0.0f, 1.0f, 0.0f};
  sky.groundColor = {0.0f, 0.0f, 0.25f};
  sky.brightness = 2.0f;
  sky.lightRadiance = {3.0f, 1.0f, 2.0f};
  sky.glowIntensity = 2.0f;
  sky.angularSizeOfLight = 0.0f;
  sky.glowSize = std::numbers::pi_v<float>;
  constexpr float pi = std::numbers::pi_v<float>;
  EXPECT_NEAR(scene::LightDataProcessor::computeSkyLightContribution(sky),
              4.0f * pi * (2.0f + 6.0f), 1e-4f);

  sky.brightness = -1.0f;
  sky.glowIntensity = -1.0f;
  EXPECT_FLOAT_EQ(scene::LightDataProcessor::computeSkyLightContribution(sky),
                  0.0f);
}

TEST(LightDataProcessor, LightCdfSelectsIntervalsAndSkipsZeroWeights)
{
  float cdf[] = {0.0f, 0.0f, 0.25f, 0.25f, 1.0f};
  EXPECT_EQ(findCdfInterval(cdf, 5, 0.0f), 1);
  EXPECT_EQ(findCdfInterval(cdf, 5, 0.24f), 1);
  EXPECT_EQ(findCdfInterval(cdf, 5, 0.25f), 3);
  EXPECT_EQ(findCdfInterval(cdf, 5, 0.99999994f), 3);
}

TEST(LightDataProcessor, AreaLightsRetainInstanceAndPrimitiveIdentity)
{
  const std::vector<glm::vec3> vertices = {
      {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {2, 0, 0}};
  const std::vector<uint32_t> indices = {0, 1, 2, 0, 0, 0, 1, 3, 2};
  scene::Scene scene;
  scene.meshData.emplace_back(vertices.size() * sizeof(glm::vec3) +
                              indices.size() * sizeof(uint32_t));
  auto& bytes = scene.meshData.back();
  std::memcpy(bytes.data(), vertices.data(),
              vertices.size() * sizeof(glm::vec3));
  std::memcpy(bytes.data() + vertices.size() * sizeof(glm::vec3),
              indices.data(), indices.size() * sizeof(uint32_t));

  shaderio::MeshPrimitive mesh{};
  mesh.triMesh.positions = {0, uint32_t(vertices.size()), sizeof(glm::vec3)};
  mesh.triMesh.indices = {uint32_t(vertices.size() * sizeof(glm::vec3)),
                          uint32_t(indices.size()), 0};
  mesh.indexType = IndexType32;
  scene.meshes.push_back(mesh);
  shaderio::Material material{};
  material.emission = glm::vec3(1.0f);
  scene.materials.push_back(material);
  shaderio::Instance instance{};
  instance.transform = glm::mat4(1.0f);
  instance.normalMatrix = glm::mat3x4(1.0f);
  instance.hit_group = MaterialType::eDiffuse;
  scene.instances.push_back(instance);
  instance.hit_group = MaterialType::eEmissive;
  scene.instances.push_back(instance);

  auto assets = std::make_shared<CapturingAssets>();
  scene::LightDataProcessor processor;
  shaderio::AreaLight light{};
  processor.uploadAreaLights(scene, assets, light);
  ASSERT_EQ(light.nTriangles, 2u);
  ASSERT_EQ(assets->buffers.size(), 3u);
  ASSERT_EQ(assets->buffers[0].size(), 2 * sizeof(shaderio::TriangleLight));
  shaderio::TriangleLight triangles[2];
  std::memcpy(triangles, assets->buffers[0].data(), sizeof(triangles));
  EXPECT_EQ(triangles[0].instanceIndex, 1u);
  EXPECT_EQ(triangles[0].primitiveIndex, 0u);
  EXPECT_EQ(triangles[1].instanceIndex, 1u);
  EXPECT_EQ(triangles[1].primitiveIndex, 2u);
  for (const auto& triangle : triangles)
  {
    EXPECT_NEAR(triangle.normal.x, 0.0f, 1e-6f);
    EXPECT_NEAR(triangle.normal.y, 0.0f, 1e-6f);
    EXPECT_NEAR(triangle.normal.z, 1.0f, 1e-6f);
    EXPECT_NEAR(triangle.invArea, 2.0f, 1e-6f);
  }
  float cdf[3];
  ASSERT_EQ(assets->buffers[1].size(), sizeof(cdf));
  std::memcpy(cdf, assets->buffers[1].data(), sizeof(cdf));
  EXPECT_FLOAT_EQ(cdf[0], 0.0f);
  EXPECT_NEAR(cdf[1], 0.5f, 1e-6f);
  EXPECT_FLOAT_EQ(cdf[2], 1.0f);
  ASSERT_EQ(assets->buffers[2].size(), 2 * sizeof(shaderio::LightAliasEntry));
  shaderio::LightAliasEntry aliases[2];
  std::memcpy(aliases, assets->buffers[2].data(), sizeof(aliases));
  EXPECT_FLOAT_EQ(aliases[0].probability, 1.0f);
  EXPECT_FLOAT_EQ(aliases[1].probability, 1.0f);
}
