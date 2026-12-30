#include "entrypoints/raytrace/ray_common.h.slang"
#include "include/bsdf/diffuse.h.slang"
#include "include/core/checker.h.slang"

/**********************************************************/
[shader("closesthit")] void
rchit_diffuse(inout HitPayload payload,
              in BuiltInTriangleIntersectionAttributes attr)
/**********************************************************/
{
  HitState state = getHitState();
  uint fetchMask = uint(FETCH::WORLD_POS) | uint(FETCH::WORLD_NORMAL) |
                   uint(FETCH::VIEW_DIR);
  if (state.material.baseColorTextureIndex > 0 ||
      state.material.checkerScale > 0.0f)
    fetchMask |= uint(FETCH::UV);
  HitGeometry hit = getHitGeometry(state, attr, fetchMask);

  const float3 worldPos = hit.worldPos;
  const float3 worldNormal = hit.worldNormal;
  const float3 viewDir = hit.viewDir;
  const Material material = state.material;

  float3 albedo = getBaseColor(material, hit.uv, float2(0.0f));
  if (material.baseColorTextureIndex > 0)
  {
    albedo *=
        textures[material.baseColorTextureIndex].SampleLevel(hit.uv, 0).xyz;
  }

  float3 emissive = material.emission;
  if (!payload.bakeIndirect || payload.emit != 0)
    payload.color += emissive * payload.weight;

  if (payload.depth == 0)
  {
    payload.albedo = albedo;
    payload.normal = worldNormal;
  }

  SceneInfo* sceneInfo = pushConst.sceneInfoAddress.get();
  DiffuseEvaluator bsdf = DiffuseEvaluator(albedo);
  LightRaySample sample = estimateDirectLightingPowerCDF(
      &sceneInfo->light, worldPos, worldNormal, bsdf, payload.seed,
      payload.depth + 1 < pushConst.renderParams.maxBounces);
  payload.color += sample.light * payload.weight;

  float3 bounceDir;
  payload.weight *= bsdf.sample(viewDir, worldNormal, payload.seed, bounceDir);
  payload.previousBsdfPdf = bsdf.pdf(bounceDir, worldNormal);

  payload.nextRayOrigin = worldPos;
  payload.nextRayDir = normalize(bounceDir);
  payload.stop = false;
  payload.emit = true;
}
