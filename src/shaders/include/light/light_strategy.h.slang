#ifndef LIGHT_STRATEGY_H
#define LIGHT_STRATEGY_H 1

#include "include/constants.h.slang"

struct LightStrategyProbabilities
{
  float analytical;
  float area;
  float environment;
  float sky;
};

enum class LightStrategy
{
  eNone,
  eAnalytical,
  eArea,
  eEnvironment,
  eSky
};

struct LightStrategySelection
{
  LightStrategy strategy;
  float pdf;
};

struct LightStrategySampler
{
  LightStrategyProbabilities probabilities;

  __init(SceneInfo* sceneInfo)
  {
    EnvmapLight envLight = sceneInfo->light.envmapLight;
    AreaLight areaLight = sceneInfo->light.areaLight;

    float wAnalytic =
        sceneInfo->light.numLights > 0 ? sceneInfo->light.totalAnalyticalPower : 0.0f;
    float wArea = areaLight.nTriangles > 0 ? areaLight.totalSum : 0.0f;
    float wEnv = sceneInfo->light.useEnv != 0 && envLight.scale > 0.0f
                     ? envLight.totalSum
                     : 0.0f;
    float wSky = 0.0f;
    if (sceneInfo->light.useSky != 0 && sceneInfo->light.useEnv == 0)
    {
      SkySimpleParameters sky = sceneInfo->light.skySimpleParam;
      float3 background =
          max(max(sky.skyColor, sky.horizonColor), sky.groundColor) *
          max(0.0f, sky.brightness);
      float3 sun = sky.lightRadiance * max(0.0f, sky.glowIntensity);
      float radius = clamp(sky.angularSizeOfLight * 0.5f + sky.glowSize, 0.001f,
                           float(M_PI));
      float sinHalfRadius = sin(radius * 0.5f);
      float sunSolidAngle = 4.0f * M_PI * sinHalfRadius * sinHalfRadius;
      float backgroundPower =
          max(0.0f, max(background.x, max(background.y, background.z)));
      float sunPower = max(0.0f, max(sun.x, max(sun.y, sun.z)));
      wSky = 4.0f * M_PI * backgroundPower + sunSolidAngle * sunPower;
    }
    probabilities = {};
    float total = wAnalytic + wArea + wEnv + wSky;
    if (total > 0.0f)
    {
      probabilities.analytical = wAnalytic / total;
      probabilities.area = wArea / total;
      probabilities.environment = wEnv / total;
      probabilities.sky = wSky / total;
    }
  }

  bool empty()
  {
    return probabilities.analytical == 0.0f && probabilities.area == 0.0f &&
           probabilities.environment == 0.0f && probabilities.sky == 0.0f;
  }

  float pdf(LightStrategy strategy)
  {
    if (strategy == LightStrategy::eAnalytical)
      return probabilities.analytical;
    if (strategy == LightStrategy::eArea)
      return probabilities.area;
    if (strategy == LightStrategy::eEnvironment)
      return probabilities.environment;
    if (strategy == LightStrategy::eSky)
      return probabilities.sky;
    return 0.0f;
  }

  // randomSample is in [0, 1).
  LightStrategySelection sample(float randomSample)
  {
    LightStrategySelection result = {};
    result.strategy = LightStrategy::eNone;
    float cdf0 = probabilities.analytical;
    float cdf1 = cdf0 + probabilities.area;
    float cdf2 = cdf1 + probabilities.environment;
    float xi = min(randomSample, 0.99999994f);
    if (xi < cdf0 && probabilities.analytical > 0.0f)
      result.strategy = LightStrategy::eAnalytical;
    else if (xi < cdf1 && probabilities.area > 0.0f)
      result.strategy = LightStrategy::eArea;
    else if (xi < cdf2 && probabilities.environment > 0.0f)
      result.strategy = LightStrategy::eEnvironment;
    else if (probabilities.sky > 0.0f)
      result.strategy = LightStrategy::eSky;
    else if (probabilities.environment > 0.0f)
      result.strategy = LightStrategy::eEnvironment;
    else if (probabilities.area > 0.0f)
      result.strategy = LightStrategy::eArea;
    else if (probabilities.analytical > 0.0f)
      result.strategy = LightStrategy::eAnalytical;
    result.pdf = pdf(result.strategy);
    return result;
  }
};

#endif
