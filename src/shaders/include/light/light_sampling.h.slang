#ifndef LIGHT_SAMPLING_H
#define LIGHT_SAMPLING_H 1

#include "include/core/rnd.h.slang"
#include "include/light/analytical_light.h.slang"
#include "include/light/area_light.h.slang"
#include "include/light/envmap.h.slang"
#include "include/light/light_strategy.h.slang"
#include "include/light/simple_sky.h.slang"
#include "shared/mis.h.slang"

struct LightRaySample
{
  float3 light;
  bool valid;
}

LightRaySample
/**********************************************************/
estimateDirectLightingPowerCDF(SceneInfo* sceneInfo, float3 worldPos,
                               float3 worldNormal, IBSDF bsdf, inout int seed,
                               bool traceContinuation)
/**********************************************************/
{
  LightRaySample sample;
  sample.light = float3(0.0f);
  sample.valid = false;
  EnvmapLight envLight = sceneInfo->light.envmapLight;
  LightStrategySampler strategySampler = LightStrategySampler(sceneInfo);
  if (strategySampler.empty())
    return sample;

  LightStrategySelection selected = strategySampler.sample(rnd(seed));
  if (selected.strategy == LightStrategy::eNone)
    return sample;

  LightSample ls;
  bool validSample = false;

  if (selected.strategy == LightStrategy::eAnalytical)
  {
    AnalyticalLightSampler analyticalSampler =
        AnalyticalLightSampler(&sceneInfo->light.punctualLights[0],
                               sceneInfo->light.numLights);
    float randomSample = rnd(seed);
    ls = analyticalSampler.sample(worldPos, randomSample);

    if (ls.intensity > 0.0f)
    {
      validSample = true;
    }
  }
  else if (selected.strategy == LightStrategy::eArea)
  {
    AreaLightSampler areaSampler = AreaLightSampler(sceneInfo->light.areaLight);
    float3 randomSample = float3(rnd(seed), rnd(seed), rnd(seed));
    ls = areaSampler.sample(worldPos, randomSample);
    if (ls.pdf > 0.0f)
      validSample = true;
  }
  else if (selected.strategy == LightStrategy::eEnvironment)
  {
    EnvmapSampler envSampler = EnvmapSampler(envLight, textures);
    float2 randomSample = float2(rnd(seed), rnd(seed));
    ls = envSampler.sample(worldPos, randomSample);
    validSample = ls.pdf > 0.0f;
  }
  else if (selected.strategy == LightStrategy::eSky)
  {
    SimpleSkySampler sky = SimpleSkySampler(sceneInfo->light.skySimpleParam);
    ls = sky.sample(worldPos, float2(rnd(seed), rnd(seed)));
    validSample = ls.pdf > 0.0f;
  }

  if (validSample)
  {
    float nDotL = dot(worldNormal, ls.direction);

    if (nDotL > 0.0f && ls.pdf > 0.0f)
    {
      float distToLight = length(ls.position - worldPos);
      float visibility =
          testShadow(worldPos, ls.direction, distToLight - 0.001f);

      if (visibility > 0.0f)
      {
        float3 brdf = bsdf.eval(ls.direction, worldNormal);

        float combinedPdf = ls.pdf * selected.pdf;
        bool useMis = traceContinuation && pushConst.renderParams.misEnabled != 0;
        float bsdfPdf = (ls.isDelta || !useMis)
                            ? 0.0f
                            : bsdf.pdf(ls.direction, worldNormal);
        float weight =
            lightSampleMisWeight(combinedPdf, bsdfPdf, ls.isDelta, useMis);

        // IBSDF::eval already includes the incident cosine.
        sample.light = weight * (brdf * ls.color * ls.intensity * visibility) /
                       combinedPdf;
      }
    }
  }

  sample.valid = true;
  return sample;
}

#endif
