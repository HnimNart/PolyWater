#include "entrypoints/raytrace/ray_common.h.slang"

/**********************************************************/
[shader("closesthit")] void
rchit_emissive(inout HitPayload payload,
               in BuiltInTriangleIntersectionAttributes attr)
/**********************************************************/
{
  HitState state = getHitState();
  uint fetchMask = uint(FETCH::WORLD_POS) | uint(FETCH::WORLD_NORMAL);
  HitGeometry hit = getHitGeometry(state, attr, fetchMask);

  bool frontFace = HitKind() == HIT_KIND_TRIANGLE_FRONT_FACE;
  if (frontFace && (!payload.bakeIndirect || payload.emit != 0))
  {
    float3 emission = state.material.emission.xyz;
    float weight = 1.0f;
    if (payload.previousBsdfPdf > 0.0f)
    {
      SceneInfo* sceneInfo = pushConst.sceneInfoAddress.get();
      Light light = sceneInfo->light;
      LightStrategySampler strategySampler = LightStrategySampler(light);
      AreaLightSampler sampler = AreaLightSampler(light.areaLight);
      float strategy_pdf = strategySampler.pdf(LightStrategy::eArea);
      float area_pdf =
          sampler.pdf(InstanceIndex(), PrimitiveIndex(), WorldRayOrigin(),
                      hit.worldPos, WorldRayDirection());
      weight = bsdfDirectLightWeight(payload.previousBsdfPdf,
                                     strategy_pdf * area_pdf,
                                     pushConst.renderParams.misEnabled != 0);
    }
    payload.color += weight * emission * payload.weight;
  }

  if (payload.depth == 0)
  {
    payload.albedo = state.material.emission.xyz;
    payload.normal = hit.worldNormal;
  }

  payload.stop = true;
  payload.emit = false;
}
