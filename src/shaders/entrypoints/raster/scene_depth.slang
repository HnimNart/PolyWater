#include "include/geometry/raster_position.h.slang"
#include "include/geometry/vertex_fetch.h.slang"
#include "shared/slang_types.h"
#include "shared/structs.h"

[[vk::push_constant]] ConstantBuffer<PushConstant> pushConst;

/**********************************************************/
[shader("vertex")] float4 vertexMain(uint vertexIndex : SV_VertexID) :
    SV_Position
/**********************************************************/
{
  SceneResources* resources = pushConst.resourcesAddress.get();
  Instance instance = resources->instances[pushConst.instanceIndex];
  MeshPrimitive mesh = resources->meshes[instance.meshIndex];
  float3 position =
      getAttribute<float3>(mesh.buffer, mesh.triMesh.positions, vertexIndex);
  float4 worldPosition;
  return rasterClipPosition(position, instance.transform,
                            pushConst.sceneInfoAddress.get()->viewProjMatrix,
                            worldPosition);
}
