#include "gltf_shared.h.slang"
#include "include/bsdf/diffuse.h.slang"
#include "include/bsdf/pbr.h.slang"
#include "include/light/lights.h.slang"
#include "shared/structs.h"

/**********************************************************/
float3 evaluateSceneLighting(SceneInfo* sceneInfo, float3 worldPos, float3 N,
                             float3 albedo, IBSDF bsdf)
/**********************************************************/
{
  float3 color = float3(0.0f);

  int lightCount = min(sceneInfo->numLights, MAX_LIGHTS);
  for (int i = 0; i < lightCount; ++i)
  {
    LightSample light = sampleLight(sceneInfo, worldPos, i);
    float3 L = normalize(light.direction);
    color += bsdf.eval(L, N) * light.color * light.intensity;
  }

  uint areaCount = sceneInfo->areaLight.nTriangles;
  if (areaCount > 0)
  {
    DevicePtr<TriangleLight> areaTris = sceneInfo->areaLight.triangles;
    uint step = max(1u, areaCount / 64u);
    float weight = float(step);
    for (uint i = 0; i < areaCount; i += step)
    {
      TriangleLight tri = areaTris.readAt(i);
      LightSample light = sampleAreaLightRepresentative(tri, worldPos);
      if (light.intensity > 0.0f)
      {
        color += bsdf.eval(light.direction, N) * light.color *
                 (light.intensity * weight);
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
      finalColor = evaluateSceneLighting(sceneInfo, stage.worldPos, N, albedo, bsdf);
      break;
    }
    case MaterialType::eEmissive:
    {
      finalColor = material.emission;
      break;
    }

    case MaterialType::eNormals:
    {
      finalColor = (stage.worldNormal.rgb + 1.0f) * 0.5f;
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
      finalColor = evaluateSceneLighting(sceneInfo, stage.worldPos, N, albedo, bsdf);
      break;
    }
  }

  output.color = float4(clamp(finalColor, float3(0.0), float3(1.0)), 1.0);
  return output;
}
