#ifndef ENVIRONMENT_LIGHT_H
#define ENVIRONMENT_LIGHT_H 1

#include "include/light/envmap.h.slang"
#include "include/light/simple_sky.h.slang"
#include "include/bsdf/ibsdf.h.slang"
#include "include/core/functions.h.slang"
#include "include/core/sampler.h.slang"
#include "include/raytrace/trace.h.slang"

// Few rays find a small sun in an environment map, and those that do are so
// bright that they leave spots. This limits a sample to a multiple of the map's
// average, which loses a bit of light.
static const float MAX_ENVIRONMENT_SAMPLE = 16.0f;

/**********************************************************/
// count must be positive.
float3 estimateRasterBackgroundLighting(Light* light, float3 worldPos, float3 N,
                                        float2 pixelPos, IBSDF bsdf, int count)
/**********************************************************/
{
  if (light->useEnv == 0 && light->useSky == 0 &&
      all(light->backgroundColor == float3(0.0f)))
    return float3(0.0f);

  float3 tangent, bitangent;
  orthonormalBasis(N, tangent, bitangent);
  float2 jitter = pixelNoise(uint2(pixelPos), 0x9e3779b9u,
                             pushConst.renderParams.seed);
  float3 lighting = float3(0.0f);
  for (int i = 0; i < count; ++i)
  {
    float2 samplePoint = float2((float(i) + jitter.x) / float(count),
                                frac(float(i) * 0.61803398875f + jitter.y));
    float3 localDir = cosineSampleHemisphere(samplePoint.x, samplePoint.y);
    float3 direction =
        localDir.x * tangent + localDir.y * bitangent + localDir.z * N;
    float pdf = localDir.z * M_1_PI;
    if (pdf <= 0.0f ||
        traceShadowQuery(worldPos, N, direction, INFINITE) == 0.0f)
      continue;

    float3 radiance = light->backgroundColor;
    if (light->useEnv == 1)
    {
      EnvmapSampler env = EnvmapSampler(light->envmapLight, textures);
      LightSample light = env.eval(worldPos, direction);
      radiance = light.color * light.intensity;
      float limit = MAX_ENVIRONMENT_SAMPLE * env.averageLuminance();
      radiance *= min(1.0f, limit / max(luminance(radiance), 1e-6f));
    }
    else if (light->useSky == 1)
    {
      SimpleSkySampler sky = SimpleSkySampler(light->skySimpleParam);
      radiance = sky.evalBackground(direction);
    }
    lighting += bsdf.eval(direction, N) * radiance / pdf;
  }
  return lighting / float(count);
}

#endif
