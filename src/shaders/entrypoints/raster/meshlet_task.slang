#include "raster_common.h.slang"

WORKGROUP_SIZE_CONSTANT kWorkgroupSize = 32;

groupshared MeshTaskPayload sharedPayload;
groupshared uint groupSurvivorCount;
groupshared uint groupVisibleStart;

/**********************************************************/
float2 projectedSphereBounds(float offset, float distance, float radius)
/**********************************************************/
{
  // Tangent lines from the camera to the sphere, along one screen axis.
  // Returns the smallest and largest offset / distance.
  float tangent = sqrt(offset * offset + distance * distance - radius * radius);
  return float2((tangent * offset - distance * radius) /
                    (tangent * distance + offset * radius),
                (tangent * offset + distance * radius) /
                    (tangent * distance - offset * radius));
}

/**********************************************************/
bool hiZCullSphere(float3 localCenter, float localRadius, float4x4 transform,
                   SceneInfo* sceneInfo)
/**********************************************************/
{
  float4 worldCenter =
      float4(mul(float4(localCenter, 1.0), transform).xyz, 1.0);
  float radius = localRadius * maxAxisScale(transform);
  float3 center = mul(worldCenter, sceneInfo->viewMatrix).xyz;

  // The camera looks down -z
  float distance = -center.z;
  if (distance - radius <= sceneInfo->nearZ)
    return false;

  // The last term is the shift of the image by the TAA jitter, zero without TAA.
  // It is subtracted because the camera looks down -z.
  float2 ndcX = projectedSphereBounds(center.x, distance, radius) *
                    sceneInfo->projMatrix[0][0] -
                sceneInfo->projMatrix[2][0];
  float2 ndcY = projectedSphereBounds(center.y, distance, radius) *
                    sceneInfo->projMatrix[1][1] -
                sceneInfo->projMatrix[2][1];
  // The projection can flip an axis
  float2 ndcMin = float2(min(ndcX.x, ndcX.y), min(ndcY.x, ndcY.y));
  float2 ndcMax = float2(max(ndcX.x, ndcX.y), max(ndcY.x, ndcY.y));

  uint width, height, mipCount;
  hiZTexture.GetDimensions(0, width, height, mipCount);
  float2 size = float2(width, height);
  uint2 last = uint2(width - 1, height - 1);
  uint2 pixelMin = min(uint2(saturate(ndcMin * 0.5 + 0.5) * size), last);
  uint2 pixelMax = min(uint2(saturate(ndcMax * 0.5 + 0.5) * size), last);

  // The first mip where the bounds touch at most 2x2 texels
  uint2 extent = pixelMax - pixelMin;
  uint maxExtent = max(extent.x, extent.y);
  uint mip = maxExtent <= 1 ? 0 : firstbithigh(maxExtent - 1) + 1;
  mip = min(mip, mipCount - 1);

  // The last texel of a mip also covers the pixels left over by odd sizes
  uint2 mipLast = max(uint2(width, height) >> mip, 1) - 1;
  int2 texelMin = int2(min(pixelMin >> mip, mipLast));
  int2 texelMax = int2(min(pixelMax >> mip, mipLast));
  float d0 = hiZTexture.Load(int3(texelMin.x, texelMin.y, mip));
  float d1 = hiZTexture.Load(int3(texelMax.x, texelMin.y, mip));
  float d2 = hiZTexture.Load(int3(texelMin.x, texelMax.y, mip));
  float d3 = hiZTexture.Load(int3(texelMax.x, texelMax.y, mip));
  float farthestDepth = max(max(d0, d1), max(d2, d3));

  float4 nearestClip =
      mul(float4(0, 0, radius - distance, 1.0), sceneInfo->projMatrix);
  return nearestClip.z / nearestClip.w > farthestDepth;
}

/**********************************************************/
bool frustumCullMeshlet(GlobalMeshletRef ref, out GPUMeshlet meshlet,
                        out float4x4 transform)
/**********************************************************/
{
  SceneInfo* sceneInfo = pushConst.sceneInfoAddress.get();
  SceneResources* sceneResources = pushConst.resourcesAddress.get();
  Instance instance = sceneResources.instances[ref.instanceIndex];
  MeshPrimitive meshIo = sceneResources.meshes[instance.meshIndex];
  meshlet = getMeshlet(meshIo.buffer, meshIo.meshlet.meshlets,
                       ref.localMeshletIndex);
  transform = instance.transform;
  return frustumCullSphere(meshlet.center, meshlet.radius, transform,
                           sceneInfo.frustumPlanes);
}

// Fills the payload with the accepted meshlets of the group. Returns their
// number, and the index of this one among them.
/**********************************************************/
uint compactSurvivors(uint threadId, bool accept, GlobalMeshletRef ref,
                      out uint emitIndex)
/**********************************************************/
{
  if (threadId == 0) groupSurvivorCount = 0;
  GroupMemoryBarrierWithGroupSync();

  uint numSurviving = 0;
  emitIndex = 0;

  __target_switch {
    case metal: {
        if (accept) {
            InterlockedAdd(groupSurvivorCount, 1, emitIndex);
        }
        GroupMemoryBarrierWithGroupSync();
        numSurviving = groupSurvivorCount;
    }
    default: {
        numSurviving = WaveActiveCountBits(accept);
        emitIndex = WavePrefixCountBits(accept);
    }
  }

  if (accept) {
    sharedPayload.meshletIndices[emitIndex] = ref.localMeshletIndex;
    sharedPayload.instanceIndices[emitIndex] = ref.instanceIndex;
  }
  return numSurviving;
}

// Whether to draw a meshlet of the scene: either the opaque or the cutout ones
/**********************************************************/
bool acceptMeshlet(uint index, bool cutout, out GlobalMeshletRef ref)
/**********************************************************/
{
  SceneInfo* sceneInfo = pushConst.sceneInfoAddress.get();
  SceneResources* sceneResources = pushConst.resourcesAddress.get();
  ref = {};
  if (index >= sceneResources.meshletRefCount)
    return false;

  ref = sceneResources.meshletRefs[index];
  uint materialIndex =
      sceneResources.instances[ref.instanceIndex].materialIndex;
  if ((sceneResources.materials[materialIndex].alphaCutoff > 0.0f) != cutout)
    return false;

  GPUMeshlet meshlet;
  float4x4 transform;
  return frustumCullMeshlet(ref, meshlet, transform) &&
         !hiZCullSphere(meshlet.center, meshlet.radius, transform, sceneInfo);
}

// Culls all opaque meshlets of the scene, and lists the visible ones
/**********************************************************/
[shader("task")]
[numthreads(kWorkgroupSize, 1, 1)]
void taskMain(uint threadId : SV_GroupIndex, uint groupId : SV_GroupID)
/**********************************************************/
{
  SceneResources* sceneResources = pushConst.resourcesAddress.get();
  GlobalMeshletRef ref;
  bool accept =
      acceptMeshlet((groupId * kWorkgroupSize) + threadId, false, ref);

  uint emitIndex;
  uint numSurviving = compactSurvivors(threadId, accept, ref, emitIndex);

  if (threadId == 0 && numSurviving > 0) {
    VisibleMeshlets* visible = sceneResources.visibleMeshlets;
    uint first;
    InterlockedAdd(visible->count, numSurviving, first);
    InterlockedMax(visible->taskGroupsX,
                   (first + numSurviving + kWorkgroupSize - 1) /
                       kWorkgroupSize);
    groupVisibleStart = first;
  }
  GroupMemoryBarrierWithGroupSync();
  if (accept)
    sceneResources.visibleMeshletRefs[groupVisibleStart + emitIndex] = ref;

  if (threadId == 0) {
    DispatchMesh(numSurviving, 1u, 1u, sharedPayload);
  }
}

// Culls all cutout meshlets of the scene. They are not listed, because
// taskVisibleMain draws without a fragment shader and would fill their holes.
/**********************************************************/
[shader("task")]
[numthreads(kWorkgroupSize, 1, 1)]
void taskCutoutMain(uint threadId : SV_GroupIndex, uint groupId : SV_GroupID)
/**********************************************************/
{
  GlobalMeshletRef ref;
  bool accept = acceptMeshlet((groupId * kWorkgroupSize) + threadId, true, ref);

  uint emitIndex;
  uint numSurviving = compactSurvivors(threadId, accept, ref, emitIndex);
  GroupMemoryBarrierWithGroupSync();
  if (threadId == 0) {
    DispatchMesh(numSurviving, 1u, 1u, sharedPayload);
  }
}

// Draws the visible meshlets of the previous frame again. They need no Hi-Z
// test, and what has left the view since is dropped here.
/**********************************************************/
[shader("task")]
[numthreads(kWorkgroupSize, 1, 1)]
void taskVisibleMain(uint threadId : SV_GroupIndex, uint groupId : SV_GroupID)
/**********************************************************/
{
  SceneResources* sceneResources = pushConst.resourcesAddress.get();
  uint globalThreadId = (groupId * kWorkgroupSize) + threadId;

  bool accept = false;
  GlobalMeshletRef ref = {};
  if (globalThreadId < sceneResources.visibleMeshlets->count) {
    ref = sceneResources.visibleMeshletRefs[globalThreadId];
    GPUMeshlet meshlet;
    float4x4 transform;
    accept = frustumCullMeshlet(ref, meshlet, transform);
  }

  uint emitIndex;
  uint numSurviving = compactSurvivors(threadId, accept, ref, emitIndex);
  GroupMemoryBarrierWithGroupSync();
  if (threadId == 0) {
    DispatchMesh(numSurviving, 1u, 1u, sharedPayload);
  }
}
