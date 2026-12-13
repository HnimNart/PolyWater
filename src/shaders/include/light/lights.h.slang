#ifndef LIGHTS_H
#define LIGHTS_H 1

#include "envmap.h.slang"
#include "include/bsdf/ibsdf.h.slang"
#include "include/core/math.h.slang"
#include "include/light/sky_functions.h.slang"
#include "include/raytrace/trace.h.slang"

struct LightSample
{
  float3 position;
  float intensity;
  float3 direction;
  float pdf;
  int type;
  float3 color;
};

/**********************************************************/
uint selectLightIndex(float randomValue, float* cdfBuffer, uint count)
/**********************************************************/
{
  uint first = 0;
  uint len = count;

  while (len > 0)
  {
    uint half = len >> 1;
    uint middle = first + half;

    if (cdfBuffer[middle] < randomValue)
    {
      first = middle + 1;
      len -= half + 1;
    }
    else
    {
      len = half;
    }
  }
  return clamp(first, 0, count - 1);
}

/**********************************************************/
LightSample sampleSunSky(SceneInfo* sceneInfo, float3 worldPos)
/**********************************************************/
{
  LightSample result = {};
  result.intensity = 0.0F;
  if (sceneInfo->useSky == 0)
  {
    return result;
  }
  result.direction = normalize(sceneInfo->skySimpleParam.sunDirection);
  result.color = sceneInfo->skySimpleParam.sunColor;
  result.intensity = sceneInfo->skySimpleParam.sunIntensity;
  result.pdf = 1.0;
  result.type = LightType::eDirectional;
  result.position = worldPos + result.direction * INFINITE;
  return result;
}

/**********************************************************/
LightSample sampleLight(SceneInfo* sceneInfo, float3 worldPos,
                        int lightIndex = 0)
/**********************************************************/
{
  LightSample result;

  PunctualLight lightRaw = sceneInfo->punctualLights[lightIndex];
  result.color = lightRaw.color;
  result.pdf = 1.0;

  if (lightRaw.type == LightType::eDirectional)
  {
    result.direction = normalize(lightRaw.direction);
    result.intensity = lightRaw.intensity;
    result.position = worldPos + result.direction * INFINITE;
    result.type = LightType::eDirectional;
  }
  else
  {
    float3 toLight = lightRaw.position - worldPos;
    float distSq = dot(toLight, toLight);
    float dist = sqrt(distSq);
    result.type = LightType::ePoint;

    result.position = lightRaw.position;
    result.direction = toLight / dist;

    float attenuation = 1.0 / max(0.01, distSq);

    if (lightRaw.type == LightType::eSpot)
    {
      result.type = LightType::eSpot;
      float theta = dot(-result.direction, normalize(lightRaw.direction));
      float angleCos = cos(lightRaw.coneAngle);
      float spotFactor = clamp((theta - angleCos) / (1.0 - angleCos), 0.0, 1.0);
      attenuation *= spotFactor;
    }
    result.intensity = lightRaw.intensity * attenuation;
  }

  return result;
}

/**********************************************************/
float3 evaluateEnvironmentLighting(SceneInfo* sceneInfo, float3 worldPos,
                                   float3 N, float2 pixelPos, IBSDF bsdf)
/**********************************************************/
{
  int count = pushConst.rasterParams.environmentSamples;
  if (count <= 0 || (sceneInfo->useEnv == 0 && sceneInfo->useSky == 0 &&
                     all(sceneInfo->backgroundColor == float3(0.0f))))
    return float3(0.0f);

  float3 tangent, bitangent;
  orthonormalBasis(N, tangent, bitangent);
  float2 jitter = hash22(uint2(pixelPos), 0x9e3779b9u);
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

    float3 radiance = sceneInfo->backgroundColor;
    if (sceneInfo->useEnv == 1)
    {
      EnvmapSampler env;
      radiance = env.evalRadiance(sceneInfo->envmapLight, direction, textures);
    }
    else if (sceneInfo->useSky == 1)
    {
      radiance = evalSimpleSkyBackground(sceneInfo->skySimpleParam, direction);
    }
    lighting += bsdf.eval(direction, N) * radiance / pdf;
  }
  return lighting / float(count);
}

/**********************************************************/
LightSample sampleAreaLightRepresentative(TriangleLight tri, float3 refPoint)
/**********************************************************/
{
  LightSample ls;
  ls.position = (tri.v0 + tri.v1 + tri.v2) /
                3.0f;  // TODO this should be sampled using barycentric coords
  ls.color = tri.emission;
  ls.intensity = 0.0f;
  ls.pdf = 1.0f;
  ls.type = LightType::eAreaLight;

  float3 toLight = ls.position - refPoint;
  float distSq = dot(toLight, toLight);
  float dist = sqrt(distSq);
  ls.direction = (dist > 1e-6f) ? (toLight / dist) : float3(0, 1, 0);

  float3 triNormal = normalize(cross(tri.v1 - tri.v0, tri.v2 - tri.v0));
  float cosThetaPrime = dot(triNormal, -ls.direction);
  if (cosThetaPrime > 1e-6f)
  {
    ls.intensity = (tri.area * cosThetaPrime) / max(0.01f, distSq);
  }

  return ls;
}

/**********************************************************/
LightSample sampleAreaLight(SceneInfo *sceneInfo, float3 refPoint,
                            inout int seed)
/**********************************************************/
{
  LightSample ls;

  ls.pdf = 0.0f;
  ls.intensity = 0.0f;
  ls.type = 3;
  ls.color = float3(0, 0, 0);
  ls.direction = float3(0, 1, 0);
  ls.position = float3(0, 0, 0);

  AreaLight areaLight = sceneInfo->areaLight;
  if (areaLight.nTriangles == 0)
    return ls;
  DevicePtr<TriangleLight> areaLightTriangles = areaLight.triangles;
  DevicePtr<float> areaLightCdf = areaLight.cdf;

  uint index = selectLightIndex(rnd(seed), areaLightCdf.get(), areaLight.nTriangles);
  TriangleLight tri = areaLightTriangles.get()[index];

  float prevCdf = (index == 0) ? 0.0f : areaLightCdf.get()[index - 1];
  float currentCdf = areaLightCdf.get()[index];
  float triSelectionPdf = currentCdf - prevCdf;

  float sqrt_r1 = sqrt(rnd(seed));
  float u = 1.0f - sqrt_r1;
  float v = rnd(seed) * sqrt_r1;

  float3 p0 = tri.v0;
  float3 p1 = tri.v1;
  float3 p2 = tri.v2;
  ls.position = (1.0f - u - v) * p0 + u * p1 + v * p2;

  float3 distVec = ls.position - refPoint;
  float distSq = dot(distVec, distVec);
  float dist = sqrt(distSq);
  ls.direction = distVec / dist;

  float3 triNormal = normalize(cross(p1 - p0, p2 - p0));
  float cosThetaPrime = dot(triNormal, -ls.direction);

  if (cosThetaPrime > 1e-6f) {
    ls.color = tri.emission;
    ls.intensity = 1.0f;

    float areaPdf = 1.0f / tri.area;
    float geomTerm = distSq / cosThetaPrime;

    ls.pdf = triSelectionPdf * (areaPdf * geomTerm);
  }

  return ls;
}

#ifdef RAY_TRACE
#include "include/raytrace/trace.h.slang"

struct LightRaySample {
  float3 light;
  bool valid;
}

LightRaySample
/**********************************************************/
sampleDirectLightingPowerCDF(SceneInfo *sceneInfo, float3 worldPos,
                             float3 worldNormal, IBSDF bsdf, inout int seed)
/**********************************************************/
{
  LightRaySample sample;
  sample.light = float3(0.0f);
  sample.valid = false;
  float3 directLighting = float3(0.0f);

  EnvmapLight envLight = sceneInfo->envmapLight;
  AreaLight areaLight = sceneInfo->areaLight;

  float wAnalytic = sceneInfo->totalAnalyticalPower;
  float wArea = areaLight.totalSum;
  float wEnv = envLight.totalSum * sceneInfo->useEnv;
  float wSky = 0.0f;
  if (sceneInfo->useSky != 0 && sceneInfo->useEnv == 0)
  {
    SkySimpleParameters sky = sceneInfo->skySimpleParam;
    float3 background = max(max(sky.skyColor, sky.horizonColor),
                            sky.groundColor) * max(0.0f, sky.brightness);
    float3 sun = sky.lightRadiance * max(0.0f, sky.glowIntensity);
    float radius = clamp(sky.angularSizeOfLight * 0.5f + sky.glowSize,
                         0.001f, M_PI);
    float sinHalfRadius = sin(radius * 0.5f);
    float sunSolidAngle = 4.0f * M_PI * sinHalfRadius * sinHalfRadius;
    float backgroundPower = max(0.0f, max(background.x, max(background.y, background.z)));
    float sunPower = max(0.0f, max(sun.x, max(sun.y, sun.z)));
    wSky = 4.0f * M_PI * backgroundPower + sunSolidAngle * sunPower;
  }

  float totalWeight = wAnalytic + wArea + wEnv + wSky;

  if (totalWeight <= 0.0f)
    return sample;

  float pAnalytic = wAnalytic / totalWeight;
  float pArea = wArea / totalWeight;
  float pEnv = wEnv / totalWeight;
  float pSky = wSky / totalWeight;

  float cdf0 = pAnalytic;
  float cdf1 = cdf0 + pArea;
  float cdf2 = cdf1 + pEnv;

  float xi = rnd(seed);

  int selectedStrategy = -1;
  float strategyPdf = 0.0f;

  if (xi < cdf0 && pAnalytic > 0.0f) {
    selectedStrategy = 0;
    strategyPdf = pAnalytic;
  } else if (xi < cdf1 && pArea > 0.0f) {
    selectedStrategy = 1;
    strategyPdf = pArea;
  } else if (xi < cdf2 && pEnv > 0.0f) {
    selectedStrategy = 2;
    strategyPdf = pEnv;
  } else if (pSky > 0.0f) {
    selectedStrategy = 3;
    strategyPdf = pSky;
  } else if (pEnv > 0.0f) {
    selectedStrategy = 2;
    strategyPdf = pEnv;
  }

  if (selectedStrategy == -1)
    return sample;

  LightSample ls;
  bool validSample = false;

  if (selectedStrategy == 0)
  {
    int lightIdx = clamp(int(rnd(seed) * sceneInfo->numLights), 0,
                         sceneInfo->numLights - 1);
    ls = sampleLight(sceneInfo, worldPos, lightIdx);

    ls.pdf *= (1.0f / float(sceneInfo->numLights));
    if (ls.intensity > 0.0f)
      validSample = true;
  } else if (selectedStrategy == 1)
  {
    ls = sampleAreaLight(sceneInfo, worldPos, seed);
    if (ls.pdf > 0.0f)
      validSample = true;
  } else if (selectedStrategy == 2)
  {

    EnvmapSampler envSampler;
    float2 randomSample = float2(rnd(seed), rnd(seed));

    float3 wi;
    float pdf;
    float3 radiance;

    envSampler.sample(envLight, randomSample, wi, pdf, radiance, textures);

    if (pdf > 0.0f) {
      ls.direction = wi;
      ls.color = radiance;
      ls.intensity = 1.0f;
      ls.pdf = pdf;
      ls.position = worldPos + wi * 1e7f;
      validSample = true;
    }
  }
  else if (selectedStrategy == 3)
  {
    SkySamplingResult sky = sampleSimpleSky(sceneInfo->skySimpleParam,
                                            float2(rnd(seed), rnd(seed)));
    ls.direction = sky.direction;
    ls.color = sky.radiance;
    ls.intensity = 1.0f;
    ls.pdf = sky.pdf;
    ls.position = worldPos + sky.direction * 1e7f;
    validSample = ls.pdf > 0.0f;
  }

  if (validSample) {
    float nDotL = dot(worldNormal, ls.direction);

    if (nDotL > 0.0f && ls.pdf > 0.0f) {
      float distToLight = length(ls.position - worldPos);
      float visibility =
          testShadow(worldPos, ls.direction, distToLight - 0.001f);

      if (visibility > 0.0f) {
        float3 brdf = bsdf.eval(ls.direction, worldNormal);

        float combinedPdf = ls.pdf * strategyPdf;

        // IBSDF::eval already includes the incident cosine.
        sample.light =
            (brdf * ls.color * ls.intensity * visibility) / combinedPdf;
      }
    }
  }

  sample.valid = true;
  return sample;
}

/**********************************************************/
float3 sampleDirectLighting(SceneInfo *sceneInfo, float3 worldPos,
                            float3 worldNormal, IBSDF bsdf)
/**********************************************************/
{
  float3 color = float3(0);
  for (int i = 0; i < sceneInfo->numLights; i++) {
    LightSample light = sampleLight(sceneInfo, worldPos, i);

    if (dot(worldNormal, light.direction) > 0.0) {
      float distToLight = length(light.position - worldPos);
      float visibility = testShadow(worldPos, light.direction, distToLight);

      if (visibility > 0.0) {
        float3 materialResponse = bsdf.eval(light.direction, worldNormal);
        float3 irradiance = light.color * light.intensity;
        color += materialResponse * irradiance * visibility;
      }
    }
  }
  return color;
}

/**********************************************************/
float3 sampleAreaLight(SceneInfo* sceneInfo, float3 worldPos,
                       float3 worldNormal, IBSDF bsdf, inout int seed)
/**********************************************************/
{

  float3 directLighting = float3(0.0f);
  if (sceneInfo->areaLight.nTriangles > 0)
  {
    LightSample areaLight = sampleAreaLight(sceneInfo, worldPos, seed);

    float nDotL = dot(worldNormal, areaLight.direction);

    if (nDotL > 0.0 && areaLight.pdf > 0.0)
    {
      float visibility =
          testShadow(worldPos, areaLight.direction,
                     length(areaLight.position - worldPos) - 0.001f);

      if (visibility > 0.0)
      {
        float3 brdf = bsdf.eval(areaLight.direction, worldNormal);

        float3 contribution =
            (brdf * areaLight.color * visibility) / areaLight.pdf;

        directLighting += contribution;
      }
    }
  }

  return directLighting;
}

/**********************************************************/
float3 evaluateDirectLightSample(LightSample ls, float3 worldPos,
                                 float3 worldNormal, IBSDF bsdf)
/**********************************************************/
{
  if (ls.pdf <= 0.0f || ls.intensity <= 0.0f ||
      dot(worldNormal, ls.direction) <= 0.0f)
    return float3(0.0f);
  float distToLight = length(ls.position - worldPos);
  float visibility = testShadow(worldPos, ls.direction, distToLight - 0.001f);
  if (visibility <= 0.0f)
    return float3(0.0f);
  // IBSDF::eval already includes the incident cosine factor.
  return bsdf.eval(ls.direction, worldNormal) * ls.color * ls.intensity *
         visibility / ls.pdf;
}

LightRaySample
/**********************************************************/
sampleDirectLightingCategories(SceneInfo* sceneInfo, float3 worldPos,
                               float3 worldNormal, IBSDF bsdf, inout int seed)
/**********************************************************/
{
  LightRaySample sample;
  sample.light = float3(0.0f);
  sample.valid = false;
  if (sceneInfo->numLights > 0 && sceneInfo->totalAnalyticalPower > 0.0f)
  {
    sample.valid = true;
    int lightIdx = clamp(int(rnd(seed) * sceneInfo->numLights), 0,
                         sceneInfo->numLights - 1);
    LightSample ls = sampleLight(sceneInfo, worldPos, lightIdx);
    ls.pdf *= 1.0f / float(sceneInfo->numLights);
    sample.light += evaluateDirectLightSample(ls, worldPos, worldNormal, bsdf);
  }
  AreaLight areaLight = sceneInfo->areaLight;
  if (areaLight.nTriangles > 0 && areaLight.totalSum > 0.0f)
  {
    sample.valid = true;
    LightSample ls = sampleAreaLight(sceneInfo, worldPos, seed);
    sample.light += evaluateDirectLightSample(ls, worldPos, worldNormal, bsdf);
  }
  EnvmapLight envLight = sceneInfo->envmapLight;
  if (sceneInfo->useEnv != 0 && envLight.totalSum > 0.0f &&
      envLight.scale > 0.0f)
  {
    sample.valid = true;
    EnvmapSampler envSampler;
    float2 randomSample = float2(rnd(seed), rnd(seed));
    LightSample ls = {};
    envSampler.sample(envLight, randomSample, ls.direction, ls.pdf, ls.color,
                      textures);
    ls.intensity = 1.0f;
    ls.position = worldPos + ls.direction * 1e7f;
    sample.light += evaluateDirectLightSample(ls, worldPos, worldNormal, bsdf);
  }
  return sample;
}

#endif
#endif
