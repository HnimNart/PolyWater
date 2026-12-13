#include "gltf_shared.h.slang"
#include "include/bsdf/diffuse.h.slang"
#include "include/bsdf/pbr.h.slang"
#include "include/light/lights.h.slang"
#include "include/light/sky_functions.h.slang"
#include "include/raytrace/trace.h.slang"
#include "shared/structs.h"

/**********************************************************/
float3 evaluateSceneLighting(SceneInfo* sceneInfo, float3 worldPos, float3 N,
                             float3 albedo, float2 pixelPos, IBSDF bsdf,
                             bool hasLightmap)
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

  if (pushConst.rasterParams.environmentSamples > 0)
    return color +
           evaluateEnvironmentLighting(sceneInfo, worldPos, N, pixelPos, bsdf);

  float3 ambient = sceneInfo->backgroundColor;
  if (sceneInfo->useSky == 1)
  {
    float3 skyUpDir = float3(0, 1, 0);
    float3 groundColor = sceneInfo->skySimpleParam.groundColor;
    float3 skyColor = sceneInfo->skySimpleParam.skyColor;
    ambient = lerp(groundColor, skyColor, dot(N, skyUpDir) * 0.5 + 0.5);
  }

  return color + (hasLightmap ? float3(0.0f) : ambient * albedo * 0.025);
}

/**********************************************************/
[shader("pixel")] PSout fragmentMain(FragmentInput stage)
/**********************************************************/
{
  SceneInfo* sceneInfo = pushConst.sceneInfoAddress.get();
  SceneResources* sceneResources = pushConst.resourcesAddress.get();
  Instance instance = sceneResources->instances[stage.instanceIndex];
  MeshPrimitive mesh = sceneResources->meshes[instance.meshIndex];
  Material material = sceneResources->materials[instance.materialIndex];
  bool hasLightmap =
      instance.lightmapTextureIndex > 0 && mesh.triMesh.lightmapUvs.count > 0;
  bool useLightmap =
      hasLightmap && pushConst.rasterParams.bakedIndirectEnabled != 0;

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
      finalColor =
          evaluateSceneLighting(sceneInfo, stage.worldPos, N, albedo,
                                stage.sv_position.xy, bsdf, hasLightmap);
      if (useLightmap)
        finalColor += textures[instance.lightmapTextureIndex]
                          .Sample(stage.lightmapTexCoord)
                          .rgb *
                      albedo * M_1_PI;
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
      finalColor =
          evaluateSceneLighting(sceneInfo, stage.worldPos, N, albedo,
                                stage.sv_position.xy, bsdf, hasLightmap);
      if (useLightmap)
        finalColor += textures[instance.lightmapTextureIndex]
                          .Sample(stage.lightmapTexCoord)
                          .rgb *
                      albedo * (1.0f - material.metallicFactor) *
                      (0.96f * M_1_PI);
      outNormal = N;
      outAlbedo = albedo;
      break;
    }
  }

  output.color = float4(max(finalColor, float3(0.0)), 1.0);
  output.normal = float4(outNormal, 1.0);
  output.albedo = float4(outAlbedo, 1.0);
  return output;
}
