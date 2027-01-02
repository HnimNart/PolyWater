#include "raster_common.h.slang"
#include "include/bsdf/diffuse.h.slang"
#include "include/bsdf/pbr.h.slang"
#include "include/core/checker.h.slang"
#include "include/core/cutout.h.slang"
#include "include/light/direct_lighting.h.slang"
#include "include/light/split_lighting.h.slang"
#include "shared/structs.h"

struct ShadedFragment
{
  SplitLighting lighting;
  float3 normal;
  float3 albedo;
};

/**********************************************************/
ShadedFragment shadeFragment(FragmentInput stage)
/**********************************************************/
{
  SceneInfo* sceneInfo = pushConst.sceneInfoAddress.get();
  SceneResources* sceneResources = pushConst.resourcesAddress.get();
  HitState state = getHitState(stage.instanceIndex);
  Material material = state.material;

  bool hasLightmap = state.instance.lightmapTextureIndex > 0 &&
                     state.mesh.triMesh.lightmapUvs.count > 0;
  RasterParams params = pushConst.rasterParams;
  bool useLightmap = hasLightmap && params.bakedIndirectEnabled != 0;

  // Derivatives must be taken outside of the switch
  float2 uvDx = ddx(stage.worldTexCoord);
  float2 uvDy = ddy(stage.worldTexCoord);
  float2 uvFootprint = max(abs(uvDx), abs(uvDy));
  float3 positionDx = ddx(stage.worldPos);
  float3 positionDy = ddy(stage.worldPos);

  ShadedFragment result = {};

  switch ((MaterialType) state.instance.hit_group)
  {
    case MaterialType::eDiffuse:
    {
      float3 N = normalize(stage.worldNormal);
      float3 albedo =
          getBaseColor(material, stage.worldTexCoord, uvFootprint);
      if (material.baseColorTextureIndex > 0)
      {
        albedo *= textures[material.baseColorTextureIndex]
                      .Sample(stage.worldTexCoord)
                      .xyz;
      }

      DiffuseEvaluator bsdf = DiffuseEvaluator(albedo);
      result.lighting = evaluateDirectLighting(
          &sceneInfo->light, stage.worldPos, N, albedo, stage.sv_position.xy,
          bsdf, params.shadowSamples, params.environmentSamples, !useLightmap);
      if (useLightmap)
        result.lighting.sharp += textures[state.instance.lightmapTextureIndex]
                                     .Sample(stage.lightmapTexCoord)
                                     .rgb *
                                 albedo * M_1_PI;
      result.lighting.sharp += material.emission;
      result.normal = N;
      result.albedo = albedo;
      break;
    }
    case MaterialType::eEmissive:
    {
      result.lighting.sharp = material.emission;
      result.normal = normalize(stage.worldNormal);
      result.albedo = material.emission;
      break;
    }

    case MaterialType::eNormals:
    {
      result.lighting.sharp = (stage.worldNormal.rgb + 1.0f) * 0.5f;
      result.normal = normalize(stage.worldNormal);
      result.albedo = result.lighting.sharp;
      break;
    }

    case MaterialType::eGltfPbr:
    default:
    {
      float3 V = normalize(sceneInfo->cameraPosition - stage.worldPos);
      float3 N = normalize(stage.worldNormal);

      float3 albedo =
          getBaseColor(material, stage.worldTexCoord, uvFootprint);
      if (material.baseColorTextureIndex > 0)
      {
        albedo *= textures[material.baseColorTextureIndex]
                      .Sample(stage.worldTexCoord)
                      .xyz;
      }

      float roughness = material.roughnessFactor;
      float metallic = material.metallicFactor;
      if (material.metallicRoughnessTextureIndex > 0)
      {
        float2 mapped = applyMetallicRoughnessMap(
            material, textures[material.metallicRoughnessTextureIndex]
                          .Sample(stage.worldTexCoord)
                          .xyz);
        roughness = mapped.x;
        metallic = mapped.y;
      }
      if (material.normalTextureIndex > 0)
      {
        float4 tangent = state.mesh.triMesh.tangents.count > 0
                             ? stage.worldTangent
                             : tangentFromUvs(N, positionDx, positionDy, uvDx,
                                              uvDy);
        N = applyNormalMap(material, N, tangent, V,
                           textures[material.normalTextureIndex]
                               .Sample(stage.worldTexCoord)
                               .xyz);
      }

      PbrEvaluator bsdf = PbrEvaluator(V, albedo, roughness, metallic);
      result.lighting = evaluateDirectLighting(
          &sceneInfo->light, stage.worldPos, N, albedo, stage.sv_position.xy,
          bsdf, params.shadowSamples, params.environmentSamples, !useLightmap);
      if (useLightmap)
      {
        result.lighting.sharp += textures[state.instance.lightmapTextureIndex]
                                     .Sample(stage.lightmapTexCoord)
                                     .rgb *
                                 albedo * (1.0f - metallic) *
                                 (0.96f * M_1_PI);
      }
      result.lighting.sharp += material.emission;
      result.normal = N;
      result.albedo = albedo;
      break;
    }
  }

  return result;
}

/**********************************************************/
PSout shadeCombined(FragmentInput stage)
/**********************************************************/
{
  ShadedFragment fragment = shadeFragment(stage);

  PSout output;
  output.color = float4(fragment.lighting.combined(), 1.0f);
  output.normal = float4(fragment.normal, 1.0);
  output.albedo = float4(fragment.albedo, 1.0);
  return output;
}

// Keeps the noisy parts of the lighting apart; see split_lighting.h.slang
/**********************************************************/
PSoutSplit shadeSplit(FragmentInput stage)
/**********************************************************/
{
  ShadedFragment fragment = shadeFragment(stage);
  SplitLightingTexels texels =
      packSplitLighting(fragment.lighting, fragment.albedo);

  PSoutSplit output;
  output.sharp = texels.sharp;
  output.normal = float4(fragment.normal, 1.0);
  output.albedo = float4(fragment.albedo, 1.0);
  output.unshadowed = texels.unshadowed;
  output.shadowRatio = texels.shadowRatio;
  output.skyLight = texels.skyLight;
  return output;
}

/**********************************************************/
void discardHoles(FragmentInput stage)
/**********************************************************/
{
  if (isCutOut(getHitState(stage.instanceIndex).material, stage.worldTexCoord))
    discard;
}

/**********************************************************/
[shader("pixel")] PSout fragmentMain(FragmentInput stage)
/**********************************************************/
{
  return shadeCombined(stage);
}

/**********************************************************/
[shader("pixel")] PSoutSplit fragmentMainSplit(FragmentInput stage)
/**********************************************************/
{
  return shadeSplit(stage);
}

// A shader with a discard writes depth late, which makes everything it draws
// slower. So only cutout objects use these.
/**********************************************************/
[shader("pixel")] PSout fragmentCutout(FragmentInput stage)
/**********************************************************/
{
  discardHoles(stage);
  return shadeCombined(stage);
}

/**********************************************************/
[shader("pixel")] PSoutSplit fragmentCutoutSplit(FragmentInput stage)
/**********************************************************/
{
  discardHoles(stage);
  return shadeSplit(stage);
}
