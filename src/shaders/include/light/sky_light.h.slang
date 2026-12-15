#ifndef SKY_LIGHT_H
#define SKY_LIGHT_H 1

#include "include/light/light_sample.h.slang"
#include "include/light/simple_sky.h.slang"
#include "include/bsdf/ibsdf.h.slang"
#include "include/core/sampler.h.slang"
#include "include/raytrace/trace.h.slang"

/**********************************************************/
float3 estimateRasterSkyAmbient(SkySimpleParameters skySimpleParam, float3 N)
/**********************************************************/
{
  float3 skyUpDir = float3(0, 1, 0);
  return lerp(skySimpleParam.groundColor, skySimpleParam.skyColor,
              dot(N, skyUpDir) * 0.5 + 0.5);
}

/**********************************************************/
LightSample evalSunSky(SkySimpleParameters skySimpleParam, float3 worldPos)
/**********************************************************/
{
  LightSample result = {};
  result.intensity = 0.0F;
  result.direction = normalize(skySimpleParam.sunDirection);
  result.color = skySimpleParam.sunColor;
  result.intensity = skySimpleParam.sunIntensity;
  result.pdf = 1.0;
  result.isDelta = true;
  result.type = LightType::eDirectional;
  result.position = worldPos + result.direction * INFINITE;
  return result;
}

/**********************************************************/
float3 estimateRasterSunLightingShadow(SkySimpleParameters skySimpleParams,
                                       float3 worldPos, float3 N, IBSDF bsdf,
                                       int shadowSamples)
/**********************************************************/
{
  float3 color = float3(0.0f);
  LightSample light = evalSunSky(skySimpleParams, worldPos);
  float3 L = normalize(light.direction);
  if (light.intensity > 0.0f && dot(N, L) > 0.0F)
  {
    float maxDist = 1e6f;
    float visibility =
        shadowSamples == 0 ? 1.0f : traceShadowQuery(worldPos, N, L, maxDist);
    if (visibility > 0.0f)
      color += bsdf.eval(L, N) * light.color * light.intensity * visibility;
  }
  return color;
}

#endif
