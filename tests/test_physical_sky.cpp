#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

#include "shaders/shared/structs.h"

#undef M_PI
#include "shaders/include/constants.h.slang"

using namespace shaderio;
using namespace glm;

inline float3 lerp(float3 a, float3 b, float t)
{
  return glm::mix(a, b, t);
}

#define __init PhysicalSkySampler
#include "shaders/include/light/physical_sky.h.slang"
#undef __init

namespace
{
SkyPhysicalParameters skyParameters()
{
  SkyPhysicalParameters params{};
  params.multiplier = 0.0f;
  params.sunDirection = normalize(float3(0.2f, 0.8f, 0.4f));
  params.sunDiskScale = 10.0f;
  params.sunDiskIntensity = 0.5f;
  return params;
}
}  // namespace

TEST(PhysicalSky, DisabledSunSamplesTheWholeSphere)
{
  auto params = skyParameters();
  params.sunDiskScale = 0.0f;
  PhysicalSkySampler sky(params);
  const float expectedPdf = 1.0f / (4.0f * std::numbers::pi_v<float>);

  for (int yIsUp : {0, 1})
  {
    sky.ss.yIsUp = yIsUp;
    auto upper = sky.sample(float3(0.0f), float2(0.25f, 0.25f));
    auto lower = sky.sample(float3(0.0f), float2(0.75f, 0.75f));
    EXPECT_GT(upper.direction.y, 0.0f);
    EXPECT_GT(upper.direction.z, 0.0f);
    EXPECT_LT(lower.direction.y, 0.0f);
    EXPECT_LT(lower.direction.z, 0.0f);
    EXPECT_NEAR(upper.pdf, expectedPdf, 1e-6f);
    EXPECT_NEAR(lower.pdf, expectedPdf, 1e-6f);
    EXPECT_NEAR(sky.pdf(-params.sunDirection), expectedPdf, 1e-6f);
  }
}

TEST(PhysicalSky, SunMixtureMatchesSamplesAndPdfForBothUpAxes)
{
  auto params = skyParameters();
  for (int yIsUp : {0, 1})
  {
    params.yIsUp = yIsUp;
    PhysicalSkySampler sky(params);
    const float elevation =
        yIsUp ? params.sunDirection.y : params.sunDirection.z;
    const float sunProbability =
        0.5f + 0.5f * params.sunDiskIntensity * elevation;
    const float radius = 1.5f * 0.00465f * params.sunDiskScale;
    const float oneMinusCos = 2.0f * std::pow(std::sin(radius * 0.5f), 2);
    const float skyPdf =
        (1.0f - sunProbability) / (4.0f * std::numbers::pi_v<float>);
    const float sunPdf =
        sunProbability / (2.0f * std::numbers::pi_v<float> * oneMinusCos);
    EXPECT_NEAR(sky.physicalSkySunProbability(), sunProbability, 1e-6f);
    EXPECT_NEAR(sky.pdf(params.sunDirection), skyPdf + sunPdf, 1e-4f);
    EXPECT_NEAR(sky.pdf(-params.sunDirection), skyPdf, 1e-6f);

    int inSun = 0;
    constexpr int grid = 128;
    for (int x = 0; x < grid; ++x)
    {
      for (int y = 0; y < grid; ++y)
      {
        float2 randomSample((x + 0.5f) / grid, (y + 0.5f) / grid);
        LightSample sample = sky.sample(float3(0.0f), randomSample);
        ASSERT_NEAR(length(sample.direction), 1.0f, 1e-5f);
        bool inside =
            dot(sample.direction, params.sunDirection) >= 1.0f - oneMinusCos;
        inSun += int(inside);
        ASSERT_NEAR(sample.pdf, skyPdf + (inside ? sunPdf : 0.0f), 1e-4f);
      }
    }
    const float expectedFraction =
        sunProbability + (1.0f - sunProbability) * oneMinusCos * 0.5f;
    EXPECT_NEAR(float(inSun) / (grid * grid), expectedFraction, 0.01f);
  }
}

TEST(PhysicalSky, SunSamplingHandlesPolesAndTinyOrDisabledDisks)
{
  auto params = skyParameters();
  for (float z : {-1.0f, 1.0f})
  {
    params.sunDirection = float3(0.0f, 0.0f, z);
    for (float scale : {1e-8f, 1.0f})
    {
      params.sunDiskScale = scale;
      PhysicalSkySampler sky(params);
      LightSample sample = sky.sample(float3(0.0f), float2(0.05f, 0.5f));
      EXPECT_NEAR(length(sample.direction), 1.0f, 1e-5f);
      EXPECT_TRUE(std::isfinite(sample.pdf));
      EXPECT_GT(sample.pdf, 0.0f);
    }
  }

  params.sunDiskScale = 0.0f;
  PhysicalSkySampler sky(params);
  EXPECT_TRUE(std::isfinite(sky.pdf(params.sunDirection)));
  params.sunDiskScale = 1.0f;
  params.sunDiskIntensity = 0.0f;
  sky = PhysicalSkySampler(params);
  EXPECT_NEAR(sky.pdf(params.sunDirection),
              1.0f / (4.0f * std::numbers::pi_v<float>), 1e-6f);
}

TEST(PhysicalSky, SamplesReturnFiniteRadiance)
{
  auto params = skyParameters();
  params.multiplier = 0.1f;
  for (int yIsUp : {0, 1})
  {
    params.yIsUp = yIsUp;
    PhysicalSkySampler sky(params);
    for (int x = 0; x < 32; ++x)
    {
      for (int y = 0; y < 32; ++y)
      {
        LightSample sample = sky.sample(
            float3(0.0f), float2((x + 0.5f) / 32.0f, (y + 0.5f) / 32.0f));
        ASSERT_TRUE(std::isfinite(sample.color.x));
        ASSERT_TRUE(std::isfinite(sample.color.y));
        ASSERT_TRUE(std::isfinite(sample.color.z));
      }
    }
  }
}
