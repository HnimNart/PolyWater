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

  __init(Light light)
  {
    EnvmapLight envLight = light.envmapLight;
    AreaLight areaLight = light.areaLight;

    float wAnalytic = light.punctual.numLights > 0 ? light.punctual.totalPower : 0.0f;
    float wArea = areaLight.nTriangles > 0 ? areaLight.totalSum : 0.0f;
    float wEnv =
        light.useEnv != 0 && envLight.scale > 0.0f ? envLight.totalSum : 0.0f;
    float wSky =
        light.useSky != 0 && light.useEnv == 0 ? light.totalSkyPower : 0.0f;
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
