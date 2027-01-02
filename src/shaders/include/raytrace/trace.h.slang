#pragma once

#include "shared/structs.h"

/**********************************************************/
float traceShadowQuery(float3 worldPos, float3 surfaceNormal, float3 L,
                       float maxDist)
/**********************************************************/
{
  RayDesc shadowRay;
  float3 direction = normalize(L);
  float3 normal = normalize(surfaceNormal);
  float offsetDistance =
      max(1e-5f,
          max(abs(worldPos.x), max(abs(worldPos.y), abs(worldPos.z))) * 1e-6f);
  float3 offset = normal * (dot(direction, normal) >= 0.0f ? offsetDistance
                                                           : -offsetDistance);
  shadowRay.Origin = worldPos + offset;
  shadowRay.Direction = direction;
  shadowRay.TMin = 0.0f;
  shadowRay.TMax = max(0.0f, maxDist - dot(offset, direction));

  RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH |
           RAY_FLAG_SKIP_CLOSEST_HIT_SHADER>
      q;
  // Only opaque surfaces casts shadows
  q.TraceRayInline(topLevelAS, 0, RAY_MASK_OPAQUE, shadowRay);
  q.Proceed();

  return (q.CommittedStatus() == COMMITTED_NOTHING) ? 1.0f : 0.0f;
}

/**********************************************************/
float traceSoftShadowCone(float3 worldPos, float3 N, float3 L, float maxDist,
                          float coneTanRadius, float2 pixelPos, int seedOffset,
                          int numSamples)
/**********************************************************/
{
  if (numSamples == 0)
  {
    return 1.0f;
  }
  float3 T, B;
  orthonormalBasis(L, T, B);

  int count = clamp(numSamples * numSamples, 1, 64);
  float2 noise = pixelNoise(uint2(pixelPos), uint(seedOffset),
                            pushConst.renderParams.seed);
  float baseAngle = noise.x * 6.2831853f;
  float visSum = 0.0f;

  for (int s = 0; s < count; ++s)
  {
    float r = sqrt((float(s) + noise.y) / float(count));
    float theta = baseAngle + float(s) * 2.39996323f;  // Golden angle
    float2 disk = float2(cos(theta), sin(theta)) * (r * coneTanRadius);
    float3 jitteredL = normalize(L + T * disk.x + B * disk.y);
    if (dot(N, jitteredL) > 0.0f)
    {
      visSum += traceShadowQuery(worldPos, N, jitteredL, maxDist);
    }
  }

  return visSum / float(count);
}

/**********************************************************/
float traceSoftShadowTriangle(TriangleLight tri, float3 worldPos, float3 N,
                              float2 pixelPos, int seedOffset, int gridSamples)
/**********************************************************/
{
  if (gridSamples == 0)
  {
    return 1.0f;
  }
  // Stratified grid over the triangle so samples cover the whole emitter evenly
  int grid = clamp(gridSamples, 1, 8);
  float invGrid = 1.0f / float(grid);

  float2 jitter = pixelNoise(uint2(pixelPos), uint(seedOffset),
                             pushConst.renderParams.seed);

  float visSum = 0.0f;
  int totalSamples = grid * grid;

  for (int gy = 0; gy < grid; ++gy)
  {
    for (int gx = 0; gx < grid; ++gx)
    {
      float r1 = (float(gx) + jitter.x) * invGrid;
      float r2 = (float(gy) + jitter.y) * invGrid;

      float sqrtR1 = sqrt(r1);
      float b0 = 1.0f - sqrtR1;
      float b1 = r2 * sqrtR1;
      float b2 = 1.0f - b0 - b1;

      float3 samplePos = b0 * tri.v0 + b1 * tri.v1 + b2 * tri.v2;
      float3 toSample = samplePos - worldPos;
      float dist = length(toSample);
      float3 dir = toSample / max(dist, 1e-6f);

      if (dot(N, dir) > 0.0f)
      {
        visSum += traceShadowQuery(worldPos, N, dir, max(0.0f, dist - EPSILON));
      }
    }
  }

  return visSum / float(totalSamples);
}
