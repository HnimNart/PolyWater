#include "gltf_shared.h.slang"
#include "include/bsdf/diffuse.h.slang"
#include "include/bsdf/pbr.h.slang"
#include "include/light/analytical_light.h.slang"
#include "include/light/area_light.h.slang"
#include "include/light/environment_light.h.slang"
#include "include/light/sky_light.h.slang"
#include "include/raytrace/trace.h.slang"
#include "shared/structs.h"

/**********************************************************/
float3 evaluateDirectSceneLighting(Light light, float3 worldPos, float3 N,
                                   float3 albedo, float2 pixelPos, IBSDF bsdf,
                                   bool useLightmap)
/**********************************************************/
{
  float3 color = float3(0.0f);
  float3 ambient = light.backgroundColor;

  int shadowSamples = pushConst.rasterParams.shadowSamples;

  if (light.useSky == 1)
    color += estimateRasterSunLightingShadow(light.skySimpleParam, worldPos, N,
                                             bsdf, shadowSamples);

  AnalyticalLightSampler analyticalSampler =
      AnalyticalLightSampler(&light.punctualLights[0], light.numLights);
  color += analyticalSampler.estimateRasterLightingShadow(worldPos, N, pixelPos,
                                                          bsdf, shadowSamples);
  AreaLightSampler areaSampler = AreaLightSampler(light.areaLight);
  color += areaSampler.estimateRasterLightingShadow(worldPos, N, pixelPos, bsdf,
                                                    shadowSamples);

  if (pushConst.rasterParams.environmentSamples > 0)
    return color + estimateEnvironmentLightingCosineShadow(
                       light, worldPos, N, pixelPos, bsdf,
                       pushConst.rasterParams.environmentSamples);
  if (light.useSky == 1)
    ambient = estimateRasterSkyAmbient(light.skySimpleParam, N);

  return color + (useLightmap ? float3(0.0f) : ambient * albedo * 0.025);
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
      finalColor = evaluateDirectSceneLighting(sceneInfo->light, stage.worldPos,
                                               N, albedo, stage.sv_position.xy,
                                               bsdf, useLightmap);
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
      finalColor = evaluateDirectSceneLighting(sceneInfo->light, stage.worldPos,
                                               N, albedo, stage.sv_position.xy,
                                               bsdf, useLightmap);
      if (useLightmap)
      {
        finalColor += textures[instance.lightmapTextureIndex]
                          .Sample(stage.lightmapTexCoord)
                          .rgb *
                      albedo * (1.0f - material.metallicFactor) *
                      (0.96f * M_1_PI);
      }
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
