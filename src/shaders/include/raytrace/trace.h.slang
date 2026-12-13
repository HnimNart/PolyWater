#pragma once

#include "shared/structs.h"

/**********************************************************/
float testShadow(float3 worldPos, float3 dirToLight, float distance)
/**********************************************************/
{
  RayDesc shadowRay;
  shadowRay.Origin = worldPos;
  shadowRay.Direction = dirToLight;
  shadowRay.TMin = EPSILON;
  shadowRay.TMax = distance - EPSILON;

  ShadowPayload shadowPayload;
  shadowPayload.isHit = true;

  TraceRay(topLevelAS,
           RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH |
               RAY_FLAG_SKIP_CLOSEST_HIT_SHADER,
           0xff, 0, 0, 1, shadowRay, shadowPayload);

  return shadowPayload.isHit ? 0.0 : 1.0;
}

/**********************************************************/
float traceShadowQuery(float3 worldPos, float3 N, float3 L, float maxDist)
/**********************************************************/
{
  RayDesc shadowRay;
  shadowRay.Origin = worldPos + N * 1e-3f;
  shadowRay.Direction = L;
  shadowRay.TMin = 1e-4f;
  shadowRay.TMax = max(1e-4f, maxDist);

  RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH |
           RAY_FLAG_SKIP_CLOSEST_HIT_SHADER>
      q;
  q.TraceRayInline(topLevelAS, 0, 0xFF, shadowRay);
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
  float baseAngle = hash22(uint2(pixelPos), uint(seedOffset)).x * 6.2831853f;
  float visSum = 0.0f;

  for (int s = 0; s < count; ++s)
  {
    float r = sqrt((float(s) + 0.5f) / float(count));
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
float traceSoftShadowTriangle(float3 worldPos, float3 N, TriangleLight tri,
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

  float2 jitter = hash22(uint2(pixelPos), uint(seedOffset) + 1024u);

  float visSum = 0.0f;
  int totalSamples = grid * grid;

  for (int gy = 0; gy < grid; ++gy)
  {
    for (int gx = 0; gx < grid; ++gx)
    {
      float2 cellRnd = hash22(uint2(pixelPos),
                              uint(seedOffset) * 32u + uint(gy * grid + gx));
      float r1 = (float(gx) + frac(jitter.x + cellRnd.x)) * invGrid;
      float r2 = (float(gy) + frac(jitter.y + cellRnd.y)) * invGrid;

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
        visSum += traceShadowQuery(worldPos, N, dir, max(0.0f, dist - 1e-2f));
      }
    }
  }

  return visSum / float(totalSamples);
}
