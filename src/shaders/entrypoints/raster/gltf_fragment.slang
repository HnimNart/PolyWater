#include "gltf_shared.h.slang"
#include "include/bsdf/diffuse.h.slang"
#include "include/bsdf/pbr.h.slang"
#include "include/light/lights.h.slang"
#include "shared/structs.h"

/**********************************************************/
float2 hash22(uint2 p, uint seedOffset)
/**********************************************************/
{
  uint3 v = uint3(p.x, p.y, seedOffset);
  v = v * 1664525u + 1013904223u;
  v.x += v.y * v.z;
  v.y += v.z * v.x;
  v.z += v.x * v.y;
  v ^= v >> 16u;
  v.x += v.y * v.z;
  v.y += v.z * v.x;
  v.z += v.x * v.y;
  return float2(v.xy) * (1.0f / 4294967296.0f);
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

  RayQuery<RAY_FLAG_FORCE_OPAQUE |
           RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH |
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

/**********************************************************/
float3 evaluateSceneLighting(SceneInfo* sceneInfo, float3 worldPos, float3 N,
                             float3 albedo, float2 pixelPos, IBSDF bsdf)
/**********************************************************/
{
  float3 color = float3(0.0f);

  if (sceneInfo.useSky == 1)
  {
    LightSample light = sampleSunSky(sceneInfo, worldPos);
    float3 L = normalize(light.direction);
    if (light.intensity > 0.0f && dot(N, L) > 0.0F)
    {

      float maxDist = 1e6f;
      float visibility = pushConst.rasterParams.shadowSamples == 0
                             ? 1.0f
                             : traceShadowQuery(worldPos, N, L, maxDist);
      if (visibility > 0.0f)
      {
        color += bsdf.eval(L, N) * light.color * light.intensity * visibility;
      }
    }
  }

  int lightCount = min(sceneInfo->numLights, MAX_LIGHTS);
  for (int i = 0; i < lightCount; ++i)
  {
    LightSample light = sampleLight(sceneInfo, worldPos, i);
    if (light.intensity <= 0.0f)
      continue;

    float3 L = normalize(light.direction);
    if (dot(N, L) <= 0.0f)
      continue;

    float maxDist = (light.type == LightType::eDirectional)
                        ? 1e6f
                        : max(0.0f, length(light.position - worldPos) - 1e-3f);
    float coneTan = (light.type == LightType::eDirectional)
                        ? 0.02f
                        : clamp(0.25f / max(maxDist, 0.25f), 0.01f, 0.15f);
    float visibility =
        traceSoftShadowCone(worldPos, N, L, maxDist, coneTan, pixelPos, i,
                            pushConst.rasterParams.shadowSamples);
    if (visibility > 0.0f)
    {
      color += bsdf.eval(L, N) * light.color * light.intensity * visibility;
    }
  }

  uint areaCount = sceneInfo->areaLight.nTriangles;
  if (areaCount > 0)
  {
    TriangleLight* areaTris = sceneInfo->areaLight.triangles.get();
    uint step = max(1u, areaCount / 64u);
    float weight = float(step);
    for (uint i = 0; i < areaCount; i += step)
    {
      TriangleLight tri = areaTris[i];
      LightSample light = sampleAreaLightRepresentative(tri, worldPos);
      if (light.intensity > 0.0f && dot(N, light.direction) > 0.0f)
      {
        float visibility =
            traceSoftShadowTriangle(worldPos, N, tri, pixelPos, int(i),
                                    pushConst.rasterParams.shadowSamples);
        if (visibility > 0.0f)
        {
          color += bsdf.eval(light.direction, N) * light.color *
                   (light.intensity * weight * visibility);
        }
      }
    }
  }

  float3 ambient = sceneInfo->backgroundColor;
  if (sceneInfo->useSky == 1)
  {
    float3 skyUpDir = float3(0, 1, 0);
    float3 groundColor = sceneInfo->skySimpleParam.groundColor;
    float3 skyColor = sceneInfo->skySimpleParam.skyColor;
    ambient = lerp(groundColor, skyColor, dot(N, skyUpDir) * 0.5 + 0.5);
  }

  return color + (ambient * albedo * 0.025);
}

/**********************************************************/
[shader("pixel")] PSout fragmentMain(FragmentInput stage)
/**********************************************************/
{
  SceneInfo* sceneInfo = pushConst.sceneInfoAddress.get();
  SceneResources* sceneResources = pushConst.resourcesAddress.get();
  Instance instance = sceneResources->instances[stage.instanceIndex];
  Material material = sceneResources->materials[instance.materialIndex];

  PSout output;
  float3 finalColor = float3(0);
  float3 outNormal = float3(0);
  float3 outAlbedo = float3(1);

  switch ((MaterialType) instance.hit_group)
  {
    case MaterialType::eDiffuse:
    {
      float3 N = normalize(stage.worldNormal);
      float3 albedo = material.baseColorFactor.xyz;
      if (material.baseColorTextureIndex > 0)
      {
        albedo *= textures[material.baseColorTextureIndex]
                      .Sample(stage.worldTexCoord)
                      .xyz;
      }

      DiffuseEvaluator bsdf = DiffuseEvaluator(albedo);
      finalColor = evaluateSceneLighting(sceneInfo, stage.worldPos, N, albedo,
                                         stage.sv_position.xy, bsdf);
      outNormal = N;
      outAlbedo = albedo;
      break;
    }
    case MaterialType::eEmissive:
    {
      finalColor = material.emission;
      outNormal = normalize(stage.worldNormal);
      outAlbedo = material.emission;
      break;
    }

    case MaterialType::eNormals:
    {
      finalColor = (stage.worldNormal.rgb + 1.0f) * 0.5f;
      outNormal = normalize(stage.worldNormal);
      outAlbedo = finalColor;
      break;
    }

    case MaterialType::eGltfPbr:
    default:
    {
      float3 V = normalize(sceneInfo->cameraPosition - stage.worldPos);
      float3 N = normalize(stage.worldNormal);

      float3 albedo = material.baseColorFactor.xyz;
      if (material.baseColorTextureIndex > 0)
      {
        albedo *= textures[material.baseColorTextureIndex]
                      .Sample(stage.worldTexCoord)
                      .xyz;
      }

      PbrEvaluator bsdf = PbrEvaluator(V, albedo, material.roughnessFactor,
                                       material.metallicFactor);
      finalColor = evaluateSceneLighting(sceneInfo, stage.worldPos, N, albedo,
                                         stage.sv_position.xy, bsdf);
      outNormal = N;
      outAlbedo = albedo;
      break;
    }
  }

  output.color = float4(clamp(finalColor, float3(0.0), float3(1.0)), 1.0);
  output.normal = float4(outNormal, 1.0);
  output.albedo = float4(outAlbedo, 1.0);
  return output;
}
