#ifndef AREA_LIGHT_H
#define AREA_LIGHT_H 1

#include "include/bsdf/ibsdf.h.slang"
#include "include/core/sampler.h.slang"
#include "include/light/light_sample.h.slang"
#include "include/light/light_strategy.h.slang"
#include "include/raytrace/trace.h.slang"
#include "include/core/cdf.h.slang"

struct AreaLightSampler
{
  AreaLight areaLight;

  __init(AreaLight light) { areaLight = light; }

  /**********************************************************/
  LightSample eval(TriangleLight tri, float3 refPoint, float3 position)
  /**********************************************************/
  {
    LightSample ls = {};
    ls.position = position;
    ls.color = tri.emission;
    ls.type = LightType::eAreaLight;
    ls.isDelta = false;

    float3 toLight = ls.position - refPoint;
    float distSq = dot(toLight, toLight);
    if (distSq <= 0.0f || tri.area <= 0.0f)
      return ls;

    ls.direction = toLight * rsqrt(distSq);
    float cosThetaPrime = dot(tri.normal, -ls.direction);
    if (cosThetaPrime > 1e-6f)
    {
      ls.intensity = 1.0f;
      // Conditional PDF of uniform triangle sampling, not of a centroid.
      ls.pdf = tri.invArea * (distSq / cosThetaPrime);
    }

    return ls;
  }

  /**********************************************************/
  LightSample sampleTriangle(TriangleLight tri, float3 refPoint,
                             float2 randomSample)
  /**********************************************************/
  {
    float r = sqrt(randomSample.x);
    float u = 1.0f - r;
    float v = randomSample.y * r;
    float3 position = tri.v0 + u * (tri.v1 - tri.v0) + v * (tri.v2 - tri.v0);
    return eval(tri, refPoint, position);
  }

  /**********************************************************/
  float3 sampleCentroid(TriangleLight tri)
  /**********************************************************/
  {
    return (tri.v0 + tri.v1 + tri.v2) / 3.0f;
  }

  /**********************************************************/
  float3 estimateRasterLightingSample(float3 worldPos, float3 N, IBSDF bsdf,
                                      int shadowSamples, inout uint seed)
  /**********************************************************/
  {
    if (areaLight.nTriangles == 0)
      return float3(0.0f);

    float selectionPdf;
    TriangleLight tri = sampleAliasTable<TriangleLight>(
        areaLight.triangles.get(), areaLight.aliasTable.get(),
        areaLight.cdf.get(), areaLight.nTriangles, rnd(seed), selectionPdf);
    int grid = clamp(shadowSamples, 1, 8);
    float3 color = float3(0.0f);
    for (int y = 0; y < grid; ++y)
    {
      for (int x = 0; x < grid; ++x)
      {
        float u = rnd(seed);
        float v = rnd(seed);
        float2 samplePos = (float2(x, y) + float2(u, v)) / float(grid);
        LightSample light = sampleTriangle(tri, worldPos, samplePos);
        if (light.pdf <= 0.0f || dot(N, light.direction) <= 0.0f)
          continue;

        float distSq =
            dot(light.position - worldPos, light.position - worldPos);
        float visibility =
            shadowSamples == 0
                ? 1.0f
                : traceShadowQuery(worldPos, N, light.direction,
                                   max(0.0f, sqrt(distSq) - 1e-2f));
        float geometry = distSq / (max(0.01f, distSq) * light.pdf);
        color += bsdf.eval(light.direction, N) * light.color *
                 (light.intensity * geometry * visibility);
      }
    }
    return color / (selectionPdf * float(grid * grid));
  }

  /**********************************************************/
  ShadowedLighting estimateRasterLighting(float3 worldPos, float3 N,
                                          float2 pixelPos, IBSDF bsdf,
                                          int shadowSamples)
  /**********************************************************/
  {
    ShadowedLighting result = {};
    uint areaCount = areaLight.nTriangles;
    if (areaCount > 0)
    {
      TriangleLight* areaTris = areaLight.triangles.get();
      uint step = max(1u, areaCount / 64u);
      float weight = float(step);
      for (uint i = 0; i < areaCount; i += step)
      {
        TriangleLight tri = areaTris[i];
        float3 position = sampleCentroid(tri);
        float3 toLight = position - worldPos;
        float distSq = dot(toLight, toLight);
        if (distSq <= 0.0f || tri.area <= 0.0f)
          continue;

        float3 direction = toLight * rsqrt(distSq);
        float cosTheta = dot(tri.normal, -direction);
        if (cosTheta > 1e-6f && dot(N, direction) > 0.0f)
        {
          float visibility = 1.0f;
          if (shadowSamples > 0)
          {
            visibility = traceSoftShadowTriangle(tri, worldPos, N, pixelPos,
                                                 int(i), shadowSamples);
          }
          // Cancel the area-sampling PDF factors in the centroid estimate.
          float geometry = tri.area * cosTheta / max(0.01f, distSq);
          float3 unshadowed = bsdf.eval(direction, N) * tri.emission *
                              (geometry * weight);
          result.unshadowed += unshadowed;
          if (visibility > 0.0f)
            result.shadowed += unshadowed * visibility;
        }
      }
    }
    return result;
  }

  /**********************************************************/
  // Alias-table alternative to sample(). Uses x to choose a triangle
  // and yz to sample a point on it. The CDF remains available for MIS.
  LightSample sampleAlias(float3 refPoint, float3 randomSample)
  {
    uint count = areaLight.nTriangles;
    if (count == 0 || areaLight.aliasTable.address == 0)
      return sample(refPoint, randomSample);

    float selectionPdf;
    TriangleLight tri = sampleAliasTable<TriangleLight>(
        areaLight.triangles.get(), areaLight.aliasTable.get(),
        areaLight.cdf.get(), count, randomSample.x, selectionPdf);
    LightSample ls = sampleTriangle(tri, refPoint, randomSample.yz);
    ls.pdf *= selectionPdf;
    return ls;
  }

  // Samples are in [0, 1): x selects a triangle, y and z a point on it.
  LightSample sample(float3 refPoint, float3 randomSample)
  /**********************************************************/
  {
    if (areaLight.nTriangles == 0)
    {
      LightSample empty = {};
      empty.type = LightType::eAreaLight;
      return empty;
    }
    DevicePtr<TriangleLight> areaLightTriangles = areaLight.triangles;
    DevicePtr<float> areaLightCdf = areaLight.cdf;

    uint index =
        uint(findCdfInterval(areaLightCdf.get(), int(areaLight.nTriangles) + 1,
                             min(randomSample.x, 0.99999994f)));
    TriangleLight tri = areaLightTriangles.get()[index];

    float prevCdf = areaLightCdf.get()[index];
    float currentCdf = areaLightCdf.get()[index + 1];
    float triSelectionPdf = currentCdf - prevCdf;

    LightSample ls = sampleTriangle(tri, refPoint, randomSample.yz);
    ls.pdf *= triSelectionPdf;
    return ls;
  }

  /**********************************************************/
  // PDF conditional on selecting the area-light strategy.
  float pdf(uint instanceIndex, uint primitiveIndex, float3 origin,
            float3 hitPosition, float3 direction)
  /**********************************************************/
  {
    // The upload orders triangles by instance and then primitive index.
    uint first = 0;
    uint count = areaLight.nTriangles;
    while (count > 0)
    {
      uint half = count >> 1;
      uint middle = first + half;
      TriangleLight candidate = areaLight.triangles.get()[middle];
      if (candidate.instanceIndex < instanceIndex ||
          (candidate.instanceIndex == instanceIndex &&
           candidate.primitiveIndex < primitiveIndex))
      {
        first = middle + 1;
        count -= half + 1;
      }
      else
        count = half;
    }
    if (first == areaLight.nTriangles)
      return 0.0f;
    TriangleLight tri = areaLight.triangles.get()[first];
    if (tri.instanceIndex != instanceIndex ||
        tri.primitiveIndex != primitiveIndex)
      return 0.0f;
    float cosLight = dot(tri.normal, -direction);
    if (cosLight <= 1e-6f)
      return 0.0f;
    float3 delta = hitPosition - origin;
    float selectionPdf =
        areaLight.cdf.get()[first + 1] - areaLight.cdf.get()[first];
    return selectionPdf * dot(delta, delta) * tri.invArea / cosLight;
  }
};

#endif
