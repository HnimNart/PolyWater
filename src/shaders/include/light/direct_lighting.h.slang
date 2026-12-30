#ifndef DIRECT_LIGHTING_H
#define DIRECT_LIGHTING_H 1

#include "include/light/analytical_light.h.slang"
#include "include/light/area_light.h.slang"
#include "include/light/environment_light.h.slang"
#include "include/light/sky_light.h.slang"
#include "include/light/split_lighting.h.slang"
#include "include/raytrace/trace.h.slang"
#include "shared/structs.h"

// Direct lighting from all lights in the scene, with shadows from ray queries
// against `topLevelAS`. `useAmbient` adds a flat ambient light when the
// environment is not sampled.
/**********************************************************/
SplitLighting evaluateDirectLighting(Light* light, float3 worldPos, float3 N,
                                     float3 albedo, float2 pixelPos, IBSDF bsdf,
                                     int shadowSamples, int environmentSamples,
                                     bool useAmbient)
/**********************************************************/
{
  SplitLighting result = {};
  result.receivesEnvironment = true;
  float3 ambient = light->backgroundColor;

  if (light->useSky == 1)
  {
    SkyRasterLighting sky = SkyRasterLighting(light->skySimpleParam);
    result.sharp += sky.estimateSunLighting(worldPos, N, bsdf, shadowSamples);
    ambient = sky.estimateAmbient(N);
  }

  // Analytical lights
  AnalyticalLightSampler analyticalSampler = AnalyticalLightSampler(
      light->punctual.lights.get(), light->punctual.numLights);
  result.lamps = analyticalSampler.estimateRasterLightingShadow(
      worldPos, N, pixelPos, bsdf, shadowSamples);

  // Area light
  AreaLightSampler areaSampler = AreaLightSampler(light->areaLight);
  ShadowedLighting area = areaSampler.estimateRasterLighting(
      worldPos, N, pixelPos, bsdf, shadowSamples);
  result.lamps.unshadowed += area.unshadowed;
  result.lamps.shadowed += area.shadowed;

  if (environmentSamples > 0)
    result.environment = estimateRasterBackgroundLighting(
        light, worldPos, N, pixelPos, bsdf, environmentSamples);
  else if (useAmbient)
    result.sharp += ambient * albedo * 0.025;
  return result;
}

#endif
