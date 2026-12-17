#include <gtest/gtest.h>

#include <limits>

#include <glm/gtc/matrix_transform.hpp>

#include "scene/lightmap/lightmap_surface.hpp"

/**********************************************************/
TEST(LightmapSurface, ReconstructsWorldPositionsAndNormals)
/**********************************************************/
{
  const std::vector<glm::vec3> positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  const std::vector<glm::vec3> normals(3, glm::normalize(glm::vec3(1, 1, 0)));
  const std::vector<uint32_t> indices = {0, 1, 2};
  const auto uv = scene::generateLightmapUvs(positions, indices, 32, 2);
  const glm::mat4 transform = glm::translate(glm::mat4(1), glm::vec3(3, 4, 5)) *
                              glm::scale(glm::mat4(1), glm::vec3(2, 1, 1));
  const auto surface =
      scene::generateLightmapSurface(uv, positions, normals, transform);
  EXPECT_EQ(surface.skippedUvTriangles, 0u);
  size_t covered = 0;
  for (const auto& sample : surface.samples)
  {
    if (!sample.covered)
      continue;
    ++covered;
    EXPECT_GE(sample.position.x, 3.0f);
    EXPECT_LE(sample.position.x, 5.0f);
    EXPECT_GE(sample.position.y, 4.0f);
    EXPECT_LE(sample.position.y, 5.0f);
    EXPECT_FLOAT_EQ(sample.position.z, 5.0f);
    EXPECT_NEAR(sample.normal.x, 0.4472136f, 1e-5f);
    EXPECT_NEAR(sample.normal.y, 0.8944272f, 1e-5f);
    EXPECT_EQ(sample.geometricNormal, glm::vec3(0, 0, 1));
  }
  EXPECT_GT(covered, 0u);
}

/**********************************************************/
TEST(LightmapSurface, RejectsSingularTransformsAndInvalidIndices)
/**********************************************************/
{
  const std::vector<glm::vec3> positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  const std::vector<uint32_t> indices = {0, 1, 2};
  auto uv = scene::generateLightmapUvs(positions, indices, 32, 2);
  EXPECT_THROW(
      scene::generateLightmapSurface(
          uv, positions, {}, glm::scale(glm::mat4(1), glm::vec3(0, 1, 1))),
      std::invalid_argument);
  uv.indices[0] = uint32_t(uv.vertices.size());
  EXPECT_THROW(scene::generateLightmapSurface(uv, positions, {}, glm::mat4(1)),
               std::invalid_argument);
}

/**********************************************************/
TEST(LightmapSurface, IdentifiesDegenerateWorldTriangles)
/**********************************************************/
{
  const std::vector<glm::vec3> positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  const std::vector<uint32_t> indices = {0, 1, 2};
  auto uv = scene::generateLightmapUvs(positions, indices, 32, 2);
  const auto translated =
      glm::translate(glm::mat4(1), glm::vec3(1e9f, 1e9f, 0));
  try
  {
    scene::generateLightmapSurface(uv, positions, {}, translated);
    FAIL() << "Expected a degenerate world-space triangle";
  }
  catch (const std::invalid_argument& e)
  {
    EXPECT_STREQ(e.what(), "Degenerate world-space triangle 0");
  }

}

/**********************************************************/
TEST(LightmapSurface, SkipsOnlyDegenerateUvTriangles)
/**********************************************************/
{
  const std::vector<glm::vec3> positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  const std::vector<uint32_t> indices = {0, 1, 2};
  auto uv = scene::generateLightmapUvs(positions, indices, 32, 2);
  const auto expected = scene::generateLightmapSurface(uv, positions, {}, glm::mat4(1));

  const uint32_t first = uint32_t(uv.vertices.size());
  for (uint32_t index : indices)
  {
    auto vertex = uv.vertices[uv.indices[index]];
    vertex.uv = uv.vertices[uv.indices[0]].uv;
    uv.vertices.push_back(vertex);
  }
  uv.indices.insert(uv.indices.end(), {first, first + 1, first + 2});
  const auto actual = scene::generateLightmapSurface(uv, positions, {}, glm::mat4(1));
  EXPECT_EQ(actual.skippedUvTriangles, 1u);
  ASSERT_EQ(actual.samples.size(), expected.samples.size());
  size_t covered = 0;
  for (size_t i = 0; i < actual.samples.size(); ++i)
  {
    EXPECT_EQ(actual.samples[i].covered, expected.samples[i].covered);
    if (actual.samples[i].covered)
    {
      ++covered;
      EXPECT_EQ(actual.samples[i].position, expected.samples[i].position);
    }
  }
  EXPECT_GT(covered, 0u);
}

/**********************************************************/
TEST(LightmapSurface, AlignsGeometricNormalForMirroredInstances)
/**********************************************************/
{
  const std::vector<glm::vec3> positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
  const std::vector<glm::vec3> normals(3, glm::vec3(0, 0, 1));
  const std::vector<uint32_t> indices = {0, 1, 2};
  const auto uv = scene::generateLightmapUvs(positions, indices, 32, 2);
  const auto surface = scene::generateLightmapSurface(
      uv, positions, normals, glm::scale(glm::mat4(1), glm::vec3(-1, 1, 1)));
  size_t covered = 0;
  for (const auto& sample : surface.samples)
  {
    if (!sample.covered)
      continue;
    ++covered;
    EXPECT_EQ(sample.geometricNormal, glm::vec3(0, 0, 1));
    EXPECT_GE(glm::dot(sample.normal, sample.geometricNormal), 0.0f);
  }
  EXPECT_GT(covered, 0u);
}

/**********************************************************/
TEST(LightmapSurface, DilatesWithoutMixingEquidistantCharts)
/**********************************************************/
{
  std::vector<scene::LightmapSurfaceSample> surface(5);
  surface[0].covered = true;
  surface[0].chart = 1;
  surface[4].covered = true;
  surface[4].chart = 2;
  std::vector<glm::vec4> irradiance(5, glm::vec4(0));
  irradiance[0] = glm::vec4(2, 0, 0, 1);
  irradiance[4] = glm::vec4(0, 3, 0, 1);
  scene::dilateLightmap(5, 1, surface, irradiance, 2);
  EXPECT_EQ(irradiance[1], irradiance[0]);
  EXPECT_EQ(irradiance[2], glm::vec4(0));
  EXPECT_EQ(irradiance[3], irradiance[4]);
}

/**********************************************************/
TEST(LightmapSurface, RejectsInvalidIrradianceBeforeDilation)
/**********************************************************/
{
  std::vector<scene::LightmapSurfaceSample> surface(2);
  surface[1].covered = true;
  std::vector<glm::vec4> irradiance(2, glm::vec4(0));
  irradiance[1].x = std::numeric_limits<float>::infinity();
  EXPECT_THROW(scene::dilateLightmap(2, 1, surface, irradiance, 1),
               std::runtime_error);
  EXPECT_EQ(irradiance[0], glm::vec4(0));
  EXPECT_THROW(scene::dilateLightmap(3, 1, surface, irradiance, 1),
               std::invalid_argument);
}

/**********************************************************/
TEST(LightmapSurface, DenoisesHdrNoiseWithoutChangingAlpha)
/**********************************************************/
{
  constexpr uint32_t width = 5;
  constexpr uint32_t height = 5;
  std::vector<scene::LightmapSurfaceSample> surface(width * height);
  std::vector<glm::vec4> irradiance(width * height);
  for (uint32_t y = 0; y < height; ++y)
    for (uint32_t x = 0; x < width; ++x)
    {
      const auto i = size_t(y) * width + x;
      surface[i].covered = true;
      surface[i].chart = 1;
      surface[i].position = glm::vec3(x, y, 0);
      surface[i].normal = surface[i].geometricNormal = glm::vec3(0, 0, 1);
      const float value = (x + y) % 2 ? 8.0f : 12.0f;
      irradiance[i] = glm::vec4(value, value * 2, value * 3, 0.25f);
    }
  const auto original = irradiance;
  scene::denoiseLightmap(width, height, surface, irradiance, 1.0f);
  double before = 0.0, after = 0.0;
  for (size_t i = 0; i < irradiance.size(); ++i)
  {
    before += std::abs(original[i].x - 10.0f);
    after += std::abs(irradiance[i].x - 10.0f);
    EXPECT_FLOAT_EQ(irradiance[i].w, original[i].w);
    EXPECT_GT(irradiance[i].z, 1.0f);
  }
  EXPECT_LT(after, before * 0.5);

  auto zeroStrength = original;
  scene::denoiseLightmap(width, height, surface, zeroStrength, 0.0f);
  EXPECT_EQ(zeroStrength, original);
  auto halfStrength = original;
  scene::denoiseLightmap(width, height, surface, halfStrength, 0.5f);
  EXPECT_NEAR(halfStrength[12].x,
              (original[12].x + irradiance[12].x) * 0.5f, 1e-5f);
}

/**********************************************************/
TEST(LightmapSurface, DenoisingRespectsChartsAndUncoveredTexels)
/**********************************************************/
{
  std::vector<scene::LightmapSurfaceSample> surface(7);
  std::vector<glm::vec4> irradiance(7, glm::vec4(0));
  for (size_t i = 0; i < surface.size(); ++i)
  {
    surface[i].covered = i != 3;
    surface[i].chart = i < 2 ? 1 : 2;
    surface[i].position = glm::vec3(float(i), 0, 0);
    surface[i].normal = surface[i].geometricNormal = glm::vec3(0, 0, 1);
    irradiance[i] = i < 2 ? glm::vec4(2, 0, 0, 1) : glm::vec4(0, 9, 0, 1);
  }
  irradiance[3] = glm::vec4(42, 43, 44, 45);
  const auto original = irradiance;
  scene::denoiseLightmap(7, 1, surface, irradiance, 1.0f);
  for (size_t i = 0; i < irradiance.size(); ++i)
    EXPECT_EQ(irradiance[i], original[i]);
}

/**********************************************************/
TEST(LightmapSurface, DenoisingRejectsDistantAndOpposingSurfacesInOneChart)
/**********************************************************/
{
  std::vector<scene::LightmapSurfaceSample> surface(7);
  std::vector<glm::vec4> irradiance(7, glm::vec4(1, 0, 0, 1));
  for (size_t i = 0; i < surface.size(); ++i)
  {
    surface[i].covered = true;
    surface[i].chart = 1;
    surface[i].position = glm::vec3(float(i), 0, 0);
    surface[i].normal = surface[i].geometricNormal = glm::vec3(0, 0, 1);
  }
  surface[3].position = glm::vec3(1000, 0, 0);
  irradiance[3] = glm::vec4(0, 100, 0, 1);
  surface[5].normal = surface[5].geometricNormal = glm::vec3(0, 0, -1);
  irradiance[5] = glm::vec4(0, 0, 100, 1);
  scene::denoiseLightmap(7, 1, surface, irradiance, 1.0f);
  EXPECT_FLOAT_EQ(irradiance[2].y, 0.0f);
  EXPECT_FLOAT_EQ(irradiance[4].y, 0.0f);
  EXPECT_FLOAT_EQ(irradiance[4].z, 0.0f);
  EXPECT_FLOAT_EQ(irradiance[5].x, 0.0f);
  EXPECT_FLOAT_EQ(irradiance[3].y, 100.0f);
}

/**********************************************************/
TEST(LightmapSurface, DenoisingRejectsInvalidInputsBeforeModifyingTexels)
/**********************************************************/
{
  std::vector<scene::LightmapSurfaceSample> surface(2);
  surface[0].covered = surface[1].covered = true;
  surface[0].normal = surface[1].normal = glm::vec3(0, 0, 1);
  surface[0].geometricNormal = surface[1].geometricNormal = glm::vec3(0, 0, 1);
  surface[1].position.x = 1.0f;
  std::vector<glm::vec4> irradiance(2, glm::vec4(1));
  irradiance[1].x = std::numeric_limits<float>::infinity();
  EXPECT_THROW(scene::denoiseLightmap(2, 1, surface, irradiance, 1.0f),
               std::runtime_error);
  EXPECT_EQ(irradiance[0], glm::vec4(1));
  EXPECT_THROW(scene::denoiseLightmap(2, 1, surface, irradiance, -0.1f),
               std::invalid_argument);
}
