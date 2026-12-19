#include "entrypoints/raytrace/ray_common.h.slang"
#include "include/bsdf/mirror.h.slang"

/**********************************************************/
[shader("closesthit")] void
rchit_mirror(inout HitPayload payload,
             in BuiltInTriangleIntersectionAttributes attr)
/**********************************************************/
{
  HitState state = getHitState();
  uint fetchMask = uint(FETCH::WORLD_POS) | uint(FETCH::WORLD_NORMAL) |
                   uint(FETCH::VIEW_DIR);
  HitGeometry hit = getHitGeometry(state, attr, fetchMask);
  const Material material = state.material;

  float3 albedo = material.baseColorFactor.xyz;
  MirrorBSDF bsdf = MirrorBSDF();
  float3 bounceDir;

  payload.weight *= albedo * bsdf.sample(hit.viewDir, hit.worldNormal,
                                         payload.seed, bounceDir);

  if (payload.depth == 0)
  {
    payload.albedo = albedo;
    payload.normal = hit.worldNormal;
  }
  payload.nextRayOrigin = hit.worldPos;
  payload.nextRayDir = normalize(bounceDir);
  payload.stop = false;
  payload.emit = true;
  payload.previousBsdfPdf = 0.0f;
}
