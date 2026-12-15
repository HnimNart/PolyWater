#include "entrypoints/raytrace/ray_common.h.slang"

/**********************************************************/
[shader("closesthit")] void
rchit_emissive(inout HitPayload payload,
               in BuiltInTriangleIntersectionAttributes attr)
/**********************************************************/
{
  HitState hit = getHitState(attr);

  Ptr<SceneResources> resources = pushConst.resourcesAddress.get();
  Instance instance = resources->instances[InstanceIndex()];
  MeshPrimitive mesh = resources->meshes[instance.meshIndex];
  int3 indices = getTriangleIndices<int3>(mesh.buffer, mesh.triMesh,
                                          PrimitiveIndex(), mesh.indexType);
  float3 p0 = mul(float4(getAttribute<float3>(
                             mesh.buffer, mesh.triMesh.positions, indices.x),
                         1.0),
                  ObjectToWorld4x3());
  float3 p1 = mul(float4(getAttribute<float3>(
                             mesh.buffer, mesh.triMesh.positions, indices.y),
                         1.0),
                  ObjectToWorld4x3());
  float3 p2 = mul(float4(getAttribute<float3>(
                             mesh.buffer, mesh.triMesh.positions, indices.z),
                         1.0),
                  ObjectToWorld4x3());
  float dotVN = dot(hit.viewDir, cross(p1 - p0, p2 - p0));
  if (dotVN > 0.0f && (!payload.bakeIndirect || payload.emit != 0))
  {
    float3 emission = hit.material.emission.xyz;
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
    payload.albedo = hit.material.emission.xyz;
    payload.normal = hit.worldNormal;
  }

  payload.stop = true;
  payload.emit = false;
}
