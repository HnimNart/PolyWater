#include "entrypoints/raytrace/ray_common.h.slang"

/**********************************************************/
[shader("raygeneration")] void bakeLightmapMain()
/**********************************************************/
{
  uint2 pixel = DispatchRaysIndex().xy;
  uint2 size = DispatchRaysDimensions().xy;
  float4 surface = albedoImage[pixel];
  if (surface.w == 0.0f)
  {
    outImage[pixel] = float4(0.0f);
    return;
  }

  float3 normal = normalize(normalImage[pixel].xyz);
  float3 geometricNormal = normalize(accumImage[pixel].xyz);
  RenderParams params = pushConst.renderParams;
  uint seed = tea((pixel.y + params.frameIdx) * size.x + pixel.x, 0);
  float3 irradiance = float3(0.0f);
  for (int s = 0; s < params.nSamples; ++s)
  {
    int sampleSeed = int(tea(seed, uint(s)));
    RayDesc ray;
    ray.Origin = surface.xyz + geometricNormal * EPSILON;
    ray.Direction = sampleCosineWeightedHemisphere(normal, sampleSeed);
    if (dot(ray.Direction, geometricNormal) <= 0.0f)
      continue;
    ray.TMin = EPSILON;
    ray.TMax = INFINITE;

    HitPayload payload;
    payload.color = float3(0.0f);
    payload.weight = float3(1.0f);
    payload.depth = 0;
    payload.seed = sampleSeed;
    payload.stop = true;
    payload.emit = false;
    payload.bakeIndirect = true;
    payload.previousBsdfPdf = 0.0f;
    payload.albedo = float3(0.0f);
    payload.normal = float3(0.0f);

    for (int bounce = 0; bounce < params.maxBounces; ++bounce)
    {
      TraceRay(topLevelAS, 0, 0xFF, 0, 0, 0, ray, payload);
      if (payload.stop)
        break;

      float survival = min(
          1.0f, max(payload.weight.r, max(payload.weight.g, payload.weight.b)));
      if (bounce > params.nBouncesRR)
      {
        if (survival <= 0.0f || rnd(payload.seed) > survival)
          break;
        payload.weight /= survival;
      }

      ray.Origin = payload.nextRayOrigin;
      ray.Direction = payload.nextRayDir;
      payload.depth = bounce + 1;
    }
    irradiance += payload.color;
  }

  irradiance = clamp(irradiance * (M_PI / float(params.nSamples)), 0.0f,
                     params.lightmapMaxIrradiance);
  outImage[pixel] = float4(irradiance, 1.0f);
}
