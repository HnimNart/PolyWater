#include "raster_common.h.slang"
#include "include/geometry/raster_position.h.slang"

/**********************************************************/
[shader("vertex")] FragmentInput vertexMain(uint vertexIndex : SV_VertexID)
/**********************************************************/
{
  int instanceIndex = pushConst.instanceIndex;

  SceneInfo* sceneInfo = pushConst.sceneInfoAddress.get();
  SceneResources* sceneResources = pushConst.resourcesAddress.get();

  Instance instance = sceneResources->instances[instanceIndex];
  MeshPrimitive meshIo = sceneResources->meshes[instance.meshIndex];

  float3 posMesh = getAttribute<float3>(meshIo.buffer, meshIo.triMesh.positions,
                                        vertexIndex);
  float3 normal =
      getAttribute<float3>(meshIo.buffer, meshIo.triMesh.normals, vertexIndex);
  float2 texCoord = getAttribute<float2>(meshIo.buffer,
                                         meshIo.triMesh.texCoords, vertexIndex);

  float4 pos;
  float4 clipPosition = rasterClipPosition(posMesh, instance.transform,
                                           sceneInfo.viewProjMatrix, pos);

  FragmentInput output;
  output.debugColor = colorFromIndex(vertexIndex);
  output.instanceIndex = instanceIndex;
  output.sv_position = clipPosition;
  output.worldPos = pos.xyz;
  output.worldNormal = normalize(mul(normal, float3x3(instance.normalMatrix)));
  output.worldTexCoord = texCoord;
  output.lightmapTexCoord = getAttribute<float2>(
      meshIo.buffer, meshIo.triMesh.lightmapUvs, vertexIndex);
  output.worldTangent = getWorldTangent(meshIo, instance, vertexIndex);

  return output;
}
