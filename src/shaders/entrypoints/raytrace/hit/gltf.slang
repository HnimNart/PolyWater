#include "entrypoints/raytrace/ray_common.h.slang"
#include "include/bsdf/diffuse.h.slang"
#include "include/bsdf/pbr.h.slang"
#include "include/core/checker.h.slang"

/**********************************************************/
[shader("closesthit")] void
rchit_gltf(inout HitPayload payload,
           in BuiltInTriangleIntersectionAttributes attr)
/**********************************************************/
{
  HitState state = getHitState();
  uint fetchMask = uint(FETCH::WORLD_POS) | uint(FETCH::WORLD_NORMAL) |
                   uint(FETCH::VIEW_DIR);
  if (state.material.baseColorTextureIndex > 0 ||
      state.material.normalTextureIndex > 0 ||
      state.material.metallicRoughnessTextureIndex > 0 ||
      state.material.checkerScale > 0.0f)
    fetchMask |= uint(FETCH::UV);
  if (state.material.normalTextureIndex > 0)
    fetchMask |= uint(FETCH::WORLD_TANGENT);
  HitGeometry hit = getHitGeometry(state, attr, fetchMask);

  const float3 worldPos = hit.worldPos;
  float3 worldNormal = hit.worldNormal;
  const float3 viewDir = hit.viewDir;
  const float2 uv = hit.uv;
  const Material material = state.material;

  float3 albedo = getBaseColor(material, uv, float2(0.0f));
  float metallic = material.metallicFactor;
  float roughness = material.roughnessFactor;
  float3 emissive = material.emission;

  if (material.baseColorTextureIndex > 0)
  {
    albedo *= textures[material.baseColorTextureIndex].SampleLevel(uv, 0).xyz;
  }
  if (material.metallicRoughnessTextureIndex > 0)
  {
    float2 mapped = applyMetallicRoughnessMap(
        material, textures[material.metallicRoughnessTextureIndex]
                      .SampleLevel(uv, 0)
                      .xyz);
    roughness = mapped.x;
    metallic = mapped.y;
  }
  if (material.normalTextureIndex > 0)
  {
    worldNormal = applyNormalMap(
        material, worldNormal, hit.worldTangent, viewDir,
        textures[material.normalTextureIndex].SampleLevel(uv, 0).xyz);
  }
  if (!payload.bakeIndirect || payload.emit != 0)
    payload.color += emissive * payload.weight;

  if (payload.depth == 0)
  {
    payload.albedo = albedo;
    payload.normal = worldNormal;
  }

  PbrEvaluator bsdf = PbrEvaluator(viewDir, albedo, roughness, metallic);
  SceneInfo* sceneInfo = pushConst.sceneInfoAddress.get();
  LightRaySample sample = estimateDirectLightingPowerCDF(
      &sceneInfo->light, worldPos, worldNormal, bsdf, payload.seed,
      payload.depth + 1 < pushConst.renderParams.maxBounces);
  payload.color += sample.light * payload.weight;

  float3 bounceDir;
  payload.weight *= bsdf.sample(viewDir, worldNormal, payload.seed, bounceDir);
  payload.previousBsdfPdf = bsdf.pdf(bounceDir, worldNormal);

  payload.nextRayOrigin = worldPos;
  payload.nextRayDir = bounceDir;
  payload.stop = payload.previousBsdfPdf <= 0.0f;
  // A normal map can send the ray into the surface
  if (material.normalTextureIndex > 0 &&
      dot(bounceDir, hit.worldNormal) <= 0.0f)
    payload.stop = true;
  payload.emit = true;
}
