#ifndef ANALYTICAL_LIGHT_H
#define ANALYTICAL_LIGHT_H 1

#include "include/core/math.h.slang"
#include "include/light/directional_light.h.slang"
#include "include/light/point_light.h.slang"
#include "include/light/spot_light.h.slang"
#include "include/bsdf/ibsdf.h.slang"
#include "include/core/sampler.h.slang"
#include "include/raytrace/trace.h.slang"

struct AnalyticalLightSampler
{
  PunctualLight* lights;
  int lightCount;

  __init(PunctualLight* analyticalLights, int count)
  {
    lights = analyticalLights;
    lightCount = min(count, MAX_LIGHTS);
  }

  /**********************************************************/
  LightSample eval(int lightIndex, float3 worldPos)
  /**********************************************************/
  {
    PunctualLight light = lights[lightIndex];
    if (light.type == LightType::eDirectional)
      return evalDirectionalLight(light, worldPos);
    if (light.type == LightType::eSpot)
      return evalSpotLight(light, worldPos);
    return evalPointLight(light, worldPos);
  }

  /**********************************************************/
  // randomSample is in [0, 1).
  LightSample sample(float3 worldPos, float randomSample)
  /**********************************************************/
  {
    if (lightCount <= 0)
    {
      LightSample empty = {};
      empty.isDelta = true;
      return empty;
    }

    int lightIndex = clamp(int(randomSample * lightCount), 0, lightCount - 1);
    LightSample lightSample = eval(lightIndex, worldPos);
    lightSample.pdf *= 1.0f / float(lightCount);
    return lightSample;
  }

  /**********************************************************/
  ShadowedLighting estimateRasterLightShadow(float3 worldPos, float3 N,
                                             float2 pixelPos, IBSDF bsdf,
                                             int shadowSamples, int lightIndex)
  /**********************************************************/
  {
    ShadowedLighting result = {};
    LightSample lightSample = eval(lightIndex, worldPos);
    if (lightSample.intensity <= 0.0f)
      return result;

    float3 L = normalize(lightSample.direction);
    if (dot(N, L) <= 0.0f)
      return result;

    float maxDist = (lightSample.type == LightType::eDirectional)
                        ? 1e6f
                        : max(0.0f, length(lightSample.position - worldPos) - 1e-3f);
    float coneTan = (lightSample.type == LightType::eDirectional)
                        ? 0.02f
                        : clamp(0.25f / max(maxDist, 0.25f), 0.01f, 0.15f);
    float visibility =
        traceSoftShadowCone(worldPos, N, L, maxDist, coneTan, pixelPos,
                            lightIndex, shadowSamples);
    result.unshadowed =
        bsdf.eval(L, N) * lightSample.color * lightSample.intensity;
    if (visibility > 0.0f)
      result.shadowed = result.unshadowed * visibility;
    return result;
  }

  /**********************************************************/
  ShadowedLighting estimateRasterLightingShadow(float3 worldPos, float3 N,
                                                float2 pixelPos, IBSDF bsdf,
                                                int shadowSamples)
  /**********************************************************/
  {
    ShadowedLighting result = {};
    for (int i = 0; i < lightCount; ++i)
    {
      ShadowedLighting light = estimateRasterLightShadow(
          worldPos, N, pixelPos, bsdf, shadowSamples, i);
      result.unshadowed += light.unshadowed;
      result.shadowed += light.shadowed;
    }
    return result;
  }
};

#endif
